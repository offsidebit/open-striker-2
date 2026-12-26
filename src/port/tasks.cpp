// Native cooperative tasks.
//
// The game engine multiplexes "tasks" on a scheduler using setjmp/longjmp with
// a separate SH-4 stack per task. Native code keeps the SH-4 call stack on
// the host stack, so each task gets a host coroutine (own host stack + own
// saved SH-4 register file) and the three task primitives are native:
//   0x0C0439EA sleep(n)          suspend the current task for n frames
//   0x0C043A2C tick(sched)       resume every task whose wake frame has come
//   0x0C0437B6 create(sched, entry, stack, size)
//
// Task manager layout (0xD7C bytes): +0x204 frame counter, +0x208 task count,
// +0x20C live tasks, +0x210 tasks[], +0xD78 current task.
// Task (0x124 bytes): +0x0C state (0 free, 1 run, 2 kill req, 3 dying),
// +0x14 wake frame, +0x18 jmp_buf (r15, r14, pr, r13..r1, mach, macl, gbr, fr0-15, fpul, fpscr).
#include <cstring>
#include <unordered_map>
#include "abi.h"
#include "host.h"
#include "rc_runtime.h"

namespace vs2 {

uint64_t g_taskSwitches = 0;     // read by the rewrite checker

namespace {

constexpr uint32_t kSetjmp = 0x0C044774, kTaskCleanup = 0x0C043892;   // cleanup: state = 0, destructor callback
constexpr uint32_t kCurSched = 0x0C1C1E98, kPrevSched = 0x0C1C1E9C;

struct Coro {
    host::Context context;       // its host stack
    Sh4Ctx regs;                 // SH-4 register file while suspended
    uint32_t task = 0;
    uint32_t gen = 0;
    Coro* resumer = nullptr;     // who to return to on sleep
    bool finished = false;
};

Coro g_main;                     // the host's original stack
Coro* g_cur = &g_main;
std::unordered_map<uint32_t, Coro*> g_coros;     // task address -> coroutine
std::unordered_map<uint32_t, uint32_t> g_taskGen; // bumped on every create

void save_regs(Coro* k) {
    const uint64_t cyc = g_cpu.cycles;
    k->regs = g_cpu;
    k->regs.cycles = cyc;
}
void load_regs(Coro* k) {
    const uint64_t cyc = g_cpu.cycles;
    g_cpu = k->regs;
    g_cpu.cycles = cyc;          // time is global
    irq_recheck();
}

void switch_to(Coro* to) {
    trial_must_not("switches tasks");
    ++g_taskSwitches;
    Coro* from = g_cur;
    save_regs(from);
    g_cur = to;
    host::switch_context(from->context, to->context);
    // back in `from`
    load_regs(from);
}

// Restore the register state a jmp_buf describes (mirrors the game's longjmp).
void load_jmpbuf(Sh4Ctx* c, uint32_t b) {
    c->r[15] = R32(b + 0);
    c->r[14] = R32(b + 4);
    c->pr = R32(b + 8);
    for (int i = 13, o = 12; i >= 1; --i, o += 4) c->r[i] = R32(b + o);
    c->mach = R32(b + 68);
    c->macl = R32(b + 72);
    c->gbr = R32(b + 76);
    for (int i = 0; i < 16; ++i) c->fr.u[i] = R32(b + 80 + i * 4);
    c->fpul = R32(b + 144);
    set_fpscr(c, R32(b + 148));
    c->r[0] = 1;
}

void task_entry() {
    Coro* self = g_cur;
    Sh4Ctx* c = &g_cpu;
    load_jmpbuf(c, self->task + 0x18);
    c->pc = c->pr;
    // A task "returns" by rts to PR; keep following control like the CPU would.
    for (int guard = 0; !self->finished; ++guard) {
        const uint32_t target = c->pc;
        rc_jump(c, target);
        if (guard > 1000000) sh4_fatal("task never settles", target);
    }
    // Unreachable in practice: finished tasks are never resumed.
    switch_to(self->resumer);
}

Coro* coro_for(uint32_t task) {
    auto it = g_coros.find(task);
    const uint32_t gen = g_taskGen[task];
    if (it != g_coros.end() && it->second->gen == gen) return it->second;
    if (it != g_coros.end() && it->second != g_cur) {   // stale context from a dead task
        host::destroy_context(it->second->context);
        delete it->second;
        g_coros.erase(it);
    }
    Coro* k = new Coro();
    k->task = task;
    k->gen = gen;
    host::create_context(k->context, task_entry);
    k->regs = g_cpu;
    g_coros[task] = k;
    return k;
}

void resume_task(uint32_t task) {
    Coro* k = coro_for(task);
    k->resumer = g_cur;
    switch_to(k);
}

}  // namespace

// sleep(n): n<0 sleeps forever.
void task_sleep(Sh4Ctx* c) {
    trial_must_not("sleeps");
    const uint32_t sched = R32(kCurSched);
    const uint32_t task = R32(sched + 0xD78);
    const int32_t n = (int32_t)c->r[4];
    W32(task + 0x14, n < 0 ? 0x7FFFFFFFu : R32(sched + 0x204) + (uint32_t)n);
    if (g_cur == &g_main || g_cur->task != task) {
        std::fprintf(stderr, "[task] sleep outside its task coroutine (task %08x)\n", task);
        c->pc = c->pr;
        return;
    }
    const uint32_t ret = c->pr;
    switch_to(g_cur->resumer);
    c->r[0] = 1;                 // setjmp "returned" 1
    c->pc = ret;                 // rts back into the task
}

// tick(sched): run one scheduler frame.
void task_manager_tick(Sh4Ctx* c) {
    const uint32_t sched = c->r[4], ret = c->pr;
    W32(kPrevSched, R32(kCurSched));
    W32(kCurSched, sched);
    const uint32_t count = R32(sched + 0x208);
    uint32_t t = sched + 0x210;
    for (uint32_t i = 0; i < count; ++i, t += 0x124) {
        W32(sched + 0xD78, t);
        const uint32_t st = R32(t + 0x0C);
        if (st == 1) {
            if (R32(t + 0x14) <= R32(sched + 0x204)) {
                resume_task(t);
                W32(kCurSched, sched);          // a task may have run a nested scheduler
            }
        } else if (st == 2) {
            W32(t + 0x0C, 3);
            W32(t + 0x20, 0x0C04391Eu);
        } else if (st == 3) {
            const Sh4Ctx saved = g_cpu;
            c->r[4] = sched;
            c->r[5] = t;
            c->pr = 0xFFFFFFF0u;
            rc_call(c, kTaskCleanup, c->pr);
            const uint64_t cyc = c->cycles;
            g_cpu = saved;
            g_cpu.cycles = cyc;
        }
    }
    W32(sched + 0x204, R32(sched + 0x204) + 1);
    W32(kCurSched, R32(kPrevSched));
    c->pc = ret;
}

// create(sched, entry, stack, size): fill the first free slot and return its index, or -1 when the scheduler is full;
// the slot gets a fresh coroutine.
void task_create(Sh4Ctx* c) {
    const uint32_t sched = c->r[4], entry = c->r[5], stack = c->r[6], words = c->r[7] >> 2, ret = c->pr;
    c->pc = ret;
    if (R32(sched + 0x208) == R32(sched + 0x20C)) {
        c->r[0] = 0xFFFFFFFFu;
        return;
    }
    uint32_t index = 0, slot = sched + 0x210;
    for (; R32(slot + 0x0C) != 0; ++index) slot += 0x124;
    W32(slot + 0x00, stack);
    W32(slot + 0x04, words);
    W32(slot + 0x08, 0);
    W32(slot + 0x0C, 1);
    W32(slot + 0x10, 0);
    W32(slot + 0x14, R32(sched + 0x204));
    W32(slot + 0x118, 0);
    W32(slot + 0x11C, 0);
    // The task's first register context: a setjmp context whose stack pointer and return address start it.
    for (uint32_t at = 0x18; at < 0x118; at += 4) W32(slot + at, 0);
    c->r[4] = slot + 0x18;
    rc_call(c, kSetjmp, ret);
    W32(slot + 0x18, stack + (words - 1) * 4);
    W32(slot + 0x20, entry);
    ++g_taskGen[slot];
    c->r[0] = index;
    c->pc = ret;
}

VS2_NATIVE_ENTRY(0x0C0439EA, task_sleep)
VS2_NATIVE_ENTRY(0x0C043A2C, task_manager_tick)
VS2_NATIVE_ENTRY(0x0C0437B6, task_create)

}  // namespace vs2
