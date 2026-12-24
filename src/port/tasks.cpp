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
#include <sys/mman.h>
#include <cstring>
#include <unordered_map>
#include "abi.h"
#include "rc_runtime.h"

namespace vs2 {

uint64_t g_taskSwitches = 0;     // read by the rewrite checker

// Switches host stacks: saves what a call preserves (x86-64 System V: rbx, rbp, r12..r15, the SSE and x87 control
// words) on the current stack, stores that stack's pointer in *from and continues with the stack `to` was saved with.
// swapcontext does the same with two system calls for a signal mask the game never changes.
extern "C" void vs2_switch_stack(void** from, void* to);
asm(R"(
    .text
    .globl vs2_switch_stack
    .type vs2_switch_stack, @function
vs2_switch_stack:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $8, %rsp
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq $8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size vs2_switch_stack, . - vs2_switch_stack
)");

namespace {

constexpr uint32_t kTaskCreate = 0x0C0437B6, kTaskCleanup = 0x0C043892;   // cleanup: state = 0, destructor callback
constexpr uint32_t kCurSched = 0x0C1C1E98, kPrevSched = 0x0C1C1E9C;
constexpr size_t kHostStack = 1u << 20;

// The saved stack of a coroutine that has not run yet: the first switch to it "returns" into `entry`.
void* initial_stack(void* stack, void (*entry)()) {
    uint64_t* top = reinterpret_cast<uint64_t*>(static_cast<char*>(stack) + kHostStack);
    *--top = 0;                                      // entry's own return address: it never returns
    *--top = reinterpret_cast<uint64_t>(entry);
    for (int i = 0; i < 6; ++i) *--top = 0;          // rbp, rbx, r12..r15
    uint32_t control[2] = {};
    asm("stmxcsr %0\n\tfnstcw %1" : "=m"(control[0]), "=m"(control[1]));
    std::memcpy(--top, control, sizeof control);
    return top;
}

struct Coro {
    void* saved = nullptr;       // host stack pointer while suspended
    void* stack = nullptr;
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
    vs2_switch_stack(&from->saved, to->saved);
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
        munmap(it->second->stack, kHostStack);
        delete it->second;
        g_coros.erase(it);
    }
    Coro* k = new Coro();
    k->task = task;
    k->gen = gen;
    k->stack = mmap(nullptr, kHostStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    k->saved = initial_stack(k->stack, task_entry);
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

// create(sched, entry, stack, size): original body, then give the slot a fresh coroutine.
void task_create(Sh4Ctx* c) {
    const uint32_t sched = c->r[4];
    run_original(c, kTaskCreate);
    const int32_t idx = (int32_t)c->r[0];
    if (idx < 0) return;
    const uint32_t slot = sched + 0x210 + (uint32_t)idx * 0x124;
    ++g_taskGen[slot];
    // Its jmp_buf (+0xBC) got the registers of whoever creates the task: with C++ callers they hold nothing of meaning.
    game::undefined_value(slot + 0xBC + 4, 4);                 // r14
    game::undefined_value(slot + 0xBC + 12, 4 * 14 + 2 * 4);   // r13 to r0, mach, macl
}

VS2_NATIVE_ENTRY(0x0C0439EA, task_sleep)
VS2_NATIVE_ENTRY(0x0C043A2C, task_manager_tick)
VS2_NATIVE_ENTRY(0x0C0437B6, task_create)

}  // namespace vs2
