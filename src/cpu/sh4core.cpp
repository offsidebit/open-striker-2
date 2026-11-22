// SH-4 CPU services shared by the native game and the development interpreter:
// fatal errors, interrupt acceptance, SLEEP and TRAPA.
#include <cstdlib>
#include "dc.h"
#include "registers.h"

namespace vs2 {

// Control-flow trace for the recompiler's discovery pass: 'C' call, 'J' jump.
void (*g_flowHook)(char kind, uint32_t site, uint32_t target) = nullptr;

#ifdef VS2_TIMING_SYNC
bool g_irqWindow = false;       // interrupts may be taken (see rc_runtime.h)
#endif

[[noreturn]] void sh4_fatal(const char* why, uint32_t pc) {
    std::fprintf(stderr, "FATAL: %s at pc=%08x (op=%04x)\n", why, pc, R16(pc));
    for (int i = 0; i < 16; ++i) std::fprintf(stderr, " r%-2d=%08x%s", i, g_cpu.r[i], (i % 4 == 3) ? "\n" : "");
    std::fprintf(stderr, " pr=%08x sr=%08x vbr=%08x\n", g_cpu.pr, get_sr(&g_cpu), g_cpu.vbr);
    print_unhandled();
    std::exit(2);
}

void sh4_check_irq(Sh4Ctx* c) {
    c->pendingIrq = 0;
    if (c->sr_rest & SR_BL) return;
    uint32_t ev = 0;
    int lvl = irq_pending_level(&ev);
    if (lvl == 0) return;
    const int imask = (c->sr_rest >> 4) & 15;
    if (lvl <= imask) {
        return;
    }
    sh4_raise_exception(c, 0x600, ev, c->pc);
    if (g_flowHook) g_flowHook('C', 0, c->pc);
}

static bool irq_deliverable(Sh4Ctx* c) {
    if (c->sr_rest & SR_BL) return false;
    uint32_t ev;
    int lvl = irq_pending_level(&ev);
    return lvl > (int)((c->sr_rest >> 4) & 15);
}

void sh4_sleep(Sh4Ctx* c) {
    for (int i = 0; i < 100000 && !g_quit; ++i) {
        c->cycles += 2000;
        hw_advance(0);
        if (irq_deliverable(c)) break;
    }
#ifdef VS2_TIMING_SYNC
    g_irqWindow = true;
#endif
    c->pendingIrq = 1;
}

void sh4_trapa(Sh4Ctx* c, uint32_t imm, uint32_t pc) {
    W32(reg::kSh4Tra, imm << 2);
    W32(reg::kSh4Expevt, 0x160);
    c->spc = pc + 2;
    c->ssr = get_sr(c);
    c->sgr = c->r[15];
    set_sr(c, get_sr(c) | SR_MD | SR_RB | SR_BL);
    c->pc = c->vbr + 0x100;
}

void rc_fpu_pr_unsupported(Sh4Ctx* c, uint32_t v) {
    std::fprintf(stderr,
                 "fatal: the game enabled double-precision FPU mode (FPSCR=%08x, pc=%08x, pr=%08x);\n"
                 "the static recompiler assumes single precision. Please report this.\n",
                 v, c->pc, c->pr);
    std::abort();
}

}  // namespace vs2
