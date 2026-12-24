// The game's original SH-4 code, run instruction by instruction from the program image in RAM.
//
// The game is native C++ (src/game). Two things still need an original function:
//   - a function nobody has rewritten, on a path no session has shown yet: it runs here, slowly but correctly, and is
//     reported so that it can be rewritten (rc_not_migrated);
//   - the rewrite checker and VS2_DISABLE_REWRITES, which run the original of a function that has a rewrite.
//
// One call of run_original is one SH-4 function: calls it makes go through rc_call (so they reach the rewrite of the
// callee, if there is one) on the host stack, and it ends where the function returns. Interrupts are taken at its entry
// and at the back edges of loops, and time passes only at idle points and hardware accesses (rc_runtime.h): the number
// of instructions executed is never visible to the game.
#include "dc.h"
#include "rc_runtime.h"

namespace vs2 {

#include "sh4_instructions.inc"

namespace {

struct Decoder {
    uint8_t id[65536];
    Decoder() {
        for (uint32_t op = 0; op < 65536; ++op) {
            id[op] = MN_unknown;
            for (const Pat& pattern : kPats)
                if ((op & pattern.mask) == pattern.val) {
                    id[op] = pattern.id;
                    break;
                }
        }
    }
};

const Decoder& decoder() {
    static const Decoder instance;
    return instance;
}

// Loops in which the game waits for something the hardware does over time: their back edge is where time passes.
bool is_idle_loop(uint32_t head) {
    switch (head & 0x1FFFFFFF) {
        case 0x0C054A86:    // ta_drain_queues: the end of the texture DMA, cleared by its interrupt
        case 0x0C11D84E:    // vmu_count_present: a slot index the maple service rewrites until the card answers
            return true;
        default: return false;
    }
}

// Original code also waits in loops that only look at the hardware, a limited number of times: what a loop accessed takes
// 64 cycles each. (The rewrites of those loops wait at an idle point.)
uint64_t g_accessesTimed = 0;
void back_edge(Sh4Ctx* c, uint32_t head) {
    if (g_hwAccesses > g_accessesTimed) c->cycles += 64 * (g_hwAccesses - g_accessesTimed);
    g_accessesTimed = g_hwAccesses;
    if (is_idle_loop(head))
        rc_idle_point(c, head);
    else if (__builtin_expect(c->pendingIrq | (c->cycles >= g_rcNextEvent) | RC_SPIN_TICK(), 0))
        rc_events(c, head);
}

int32_t branch_offset8(uint16_t op) { return static_cast<int8_t>(op & 0xFF) * 2; }
int32_t branch_offset12(uint16_t op) { return static_cast<int32_t>(static_cast<uint32_t>(op) << 20) >> 19; }

}  // namespace

void run_original(Sh4Ctx* c, uint32_t entry) {
    static const Decoder& decode = decoder();
    const auto step = [c](uint32_t at) {
        const uint16_t op = R16(at);
        interp_exec(c, op, at, decode.id[op]);
        // As in the rewrites, an interrupt that waited for the mask to change is taken there.
        if (decode.id[op] == MN_ldc_sr || decode.id[op] == MN_ldcl_sr) RC_CHECK(c, at + 2);
    };
    const auto delay_slot = [&](uint32_t at) {
        switch (decode.id[R16(at)]) {
            case MN_unknown: case MN_bt: case MN_bf: case MN_bts: case MN_bfs: case MN_bra: case MN_bsr: case MN_jmp:
            case MN_jsr: case MN_braf: case MN_bsrf: case MN_rts: case MN_rte: case MN_trapa:
                sh4_fatal("illegal delay slot", at);
        }
        step(at);
    };

    RC_CHECK(c, entry);
    g_accessesTimed = g_hwAccesses;
    uint32_t pc = entry;
    while (true) {
        const uint16_t op = R16(pc);
        const int id = decode.id[op];
        switch (id) {
            case MN_bt:
            case MN_bf:
            case MN_bts:
            case MN_bfs: {
                const bool delayed = id == MN_bts || id == MN_bfs;
                const bool taken = (id == MN_bt || id == MN_bts) == (c->t != 0);
                const uint32_t target = pc + 4 + static_cast<uint32_t>(branch_offset8(op));
                if (delayed) delay_slot(pc + 2);
                if (!taken) {
                    pc += delayed ? 4 : 2;
                    break;
                }
                if (target <= pc) back_edge(c, target);
                pc = target;
                break;
            }
            case MN_bra: {
                const uint32_t target = pc + 4 + static_cast<uint32_t>(branch_offset12(op));
                delay_slot(pc + 2);
                if ((target & 0x1FFFFFFF) != (entry & 0x1FFFFFFF))
                    if (const RcFunc native = rc_native(target)) return native(c);   // a tail call
                if (target <= pc) back_edge(c, target);
                pc = target;
                break;
            }
            case MN_bsr:
            case MN_jsr:
            case MN_bsrf: {
                const uint32_t returnTo = pc + 4;
                uint32_t target = c->r[(op >> 8) & 15];
                if (id == MN_bsr) target = returnTo + static_cast<uint32_t>(branch_offset12(op));
                if (id == MN_bsrf) target += returnTo;
                c->pr = returnTo;
                delay_slot(pc + 2);
                RC_TCALL(c, target);
                rc_call(c, target, returnTo);
                pc = returnTo;
                break;
            }
            case MN_jmp:
            case MN_braf: {
                const uint32_t target = c->r[(op >> 8) & 15] + (id == MN_braf ? pc + 4 : 0);
                delay_slot(pc + 2);
                // A tail call, or a jump within the function (a switch table): only the first can reach a rewrite.
                if (bios_is_hle(target) || rc_native(target)) return rc_jump(c, target);
                pc = target;
                break;
            }
            case MN_rts: {
                const uint32_t target = c->pr;
                delay_slot(pc + 2);
                c->pc = target;
                return;
            }
            case MN_rte: {
                const uint32_t target = c->spc;
                set_sr(c, c->ssr);
                delay_slot(pc + 2);
                c->pc = target;
                return;
            }
            case MN_trapa:
                rc_trapa(c, op & 0xFF, pc);
                pc += 2;
                break;
            case MN_sleep:
                sh4_sleep(c);
                pc += 2;
                back_edge(c, pc);
                break;
            case MN_unknown: sh4_fatal("undecodable instruction reached", pc);
            default:
                step(pc);
                pc += 2;
        }
    }
}

}  // namespace vs2
