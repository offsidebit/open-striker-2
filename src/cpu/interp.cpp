// Reference interpreter: a development oracle for the static recompiler
// (vs2_headless / vs2_interp only - the game executable `vs2` contains no
// interpreter). Opcode bodies are generated from tools/recomp/sem.py (gen/interp/interp_gen.inc).
#include <cstdlib>
#include "dc.h"

namespace vs2 {

#include "interp_gen.inc"

static uint8_t g_dec[65536];
static bool g_decReady = false;

static void build_decoder() {
    for (uint32_t op = 0; op < 65536; ++op) {
        g_dec[op] = MN_unknown;
        for (const Pat& p : kPats)
            if ((op & p.mask) == p.val) {
                g_dec[op] = p.id;
                break;
            }
    }
    g_decReady = true;
}

const char* mn_name(uint16_t op) {
    if (!g_decReady) build_decoder();
    return kMnNames[g_dec[op]];
}

static inline void exec_slot(Sh4Ctx* c, uint32_t a) {
    const uint16_t op = R16(a);
    const int id = g_dec[op];
    switch (id) {
        case MN_bt:
        case MN_bf:
        case MN_bts:
        case MN_bfs:
        case MN_bra:
        case MN_bsr:
        case MN_jmp:
        case MN_jsr:
        case MN_braf:
        case MN_bsrf:
        case MN_rts:
        case MN_rte:
        case MN_trapa: sh4_fatal("branch in delay slot", a);
    }
    ++c->cycles;
    interp_exec(c, op, a, id);
}

extern void (*g_flowHook)(char kind, uint32_t site, uint32_t target);   // rt/sh4core.cpp
extern FILE* g_callLog;
void call_log(Sh4Ctx* c, uint32_t target);
// Optional trace hook for diffing against the recompiler.
void (*g_interpHook)(Sh4Ctx*, uint32_t pc) = nullptr;

// Native overrides the interpreter should call instead of interpreting (unused
// in the shipped build, which has no interpreter).
bool (*g_interpNativeHook)(Sh4Ctx*, uint32_t pc) = nullptr;
uint32_t g_interpStopPc = 0, g_interpStopSp = 0;
bool g_interpStopEnabled = false;

uint64_t interp_run(uint64_t maxInstr) {
    if (!g_decReady) build_decoder();
    Sh4Ctx* c = &g_cpu;
    uint64_t start = c->cycles, nextHw = c->cycles + 256;
    while (!g_quit && c->cycles - start < maxInstr) {
        if (c->pendingIrq) sh4_check_irq(c);
        const uint32_t pc = c->pc;
        if (g_interpStopEnabled && (pc & 0x1FFFFFFF) == g_interpStopPc && c->r[15] >= g_interpStopSp) break;
        if (bios_is_hle(pc)) {
            bios_call(c, pc);
            c->pc = c->pr;
            continue;
        }
        if (g_interpNativeHook && g_interpNativeHook(c, pc)) continue;
        if (g_interpHook) g_interpHook(c, pc);
        const uint16_t op = R16(pc);
        const int id = g_dec[op];
        ++c->cycles;
        switch (id) {
            case MN_bt:
            case MN_bf: {
                const bool take = (id == MN_bt) == (c->t != 0);
                c->pc = take ? pc + 4 + (uint32_t)((int32_t)(int8_t)(op & 0xFF) * 2) : pc + 2;
                break;
            }
            case MN_bts:
            case MN_bfs: {
                const bool take = (id == MN_bts) == (c->t != 0);
                exec_slot(c, pc + 2);
                c->pc = take ? pc + 4 + (uint32_t)((int32_t)(int8_t)(op & 0xFF) * 2) : pc + 4;
                break;
            }
            case MN_bra:
            case MN_bsr: {
                int32_t d = op & 0xFFF;
                if (d & 0x800) d -= 0x1000;
                const uint32_t tgt = pc + 4 + (uint32_t)(d * 2);
                if (id == MN_bsr) c->pr = pc + 4;
                exec_slot(c, pc + 2);
                if (id == MN_bsr && g_callLog) call_log(c, tgt);
                c->pc = tgt;
                break;
            }
            case MN_jmp:
            case MN_jsr:
            case MN_braf:
            case MN_bsrf: {
                const int n = (op >> 8) & 15;
                uint32_t tgt = c->r[n];
                if (id == MN_braf || id == MN_bsrf) tgt += pc + 4;
                if (id == MN_jsr || id == MN_bsrf) c->pr = pc + 4;
                if (g_flowHook) g_flowHook((id == MN_jsr || id == MN_bsrf) ? 'C' : 'J', pc, tgt);
                exec_slot(c, pc + 2);
                if ((id == MN_jsr || id == MN_bsrf) && g_callLog) call_log(c, tgt);
                c->pc = tgt;
                break;
            }
            case MN_rts: {
                const uint32_t tgt = c->pr;
                exec_slot(c, pc + 2);
                c->pc = tgt;
                break;
            }
            case MN_rte: {
                const uint32_t tgt = c->spc;
                set_sr(c, c->ssr);
                exec_slot(c, pc + 2);
                c->pc = tgt;
                break;
            }
            case MN_trapa: sh4_trapa(c, op & 0xFF, pc); break;
            case MN_unknown: sh4_fatal("unknown opcode", pc);
            default: interp_exec(c, op, pc, id); c->pc = pc + 2;
        }
        if (c->cycles >= nextHw) {
            hw_advance(0);
            nextHw = c->cycles + 256;
        }
    }
    return c->cycles - start;
}

}  // namespace vs2
