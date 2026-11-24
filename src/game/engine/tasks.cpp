// The global cooperative task manager and the start-up steps around it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kGlobalManager = 0x0C1C01C8;      // word: the global task manager
constexpr uint32_t kTaskState = 0x0C1C03A0;          // task manager state, cleared at start-up
constexpr uint32_t kTaskStateBytes = 6904;
constexpr uint32_t kCurrentScheduler = 0x0C1C1E98;   // task_current_scheduler
constexpr uint32_t kPreviousScheduler = 0x0C1C1E9C;  // task_previous_scheduler
constexpr uint32_t kTaskWord1EA0 = 0x0C1C1EA0;
constexpr uint32_t kGlobalTaskSlots = 8;

constexpr uint32_t kMemSetBytes = 0x0C03CE68;        // memset(destination, value, count)
constexpr uint32_t kTaskStateReset = 0x0C043700;
constexpr uint32_t kTaskManagerCreate = 0x0C043720;  // task_manager_create(slots)
constexpr uint32_t kTaskCreate = 0x0C0437B6;         // task_create(manager, entry, a, b)
constexpr uint32_t kIrqInitLite = 0x0C02249A;
constexpr uint32_t kMemoryInit = 0x0C03CEA8;
constexpr uint32_t kSetjmp = 0x0C044774;             // c_setjmp(buffer)
constexpr uint32_t kTaskSleep = 0x0C0439EA;          // task_sleep(frames) (native: src/port/tasks.cpp)
constexpr uint32_t kTaskManagerTick = 0x0C043A2C;    // task_manager_tick(manager) (native: src/port/tasks.cpp)

// The two task managers (3452 bytes each; word 0 = in use) and the words task_manager_create fills in.
constexpr uint32_t kTaskManagers = 0x0C1C03A0;
constexpr uint32_t kTaskManagerBytes = 3452;
constexpr uint32_t kTaskManagerCount = 2;
constexpr uint32_t kManagerContext = 260;            // the manager's jmp_buf, after a 4-byte header
constexpr uint32_t kManagerContextBytes = 256;
constexpr uint32_t kManagerWord516 = 516;
constexpr uint32_t kManagerEntry = 520;
constexpr uint32_t kManagerWord524 = 524;
constexpr uint32_t kManagerTasks = 528;
constexpr uint32_t kManagerTasksBytes = 2920;
constexpr uint32_t kManagersInUse = 0x0C1C1EA0;      // count of managers created
// The address after task_manager_create's call of c_setjmp: the return address the jmp_buf records.
constexpr uint32_t kAfterSetjmp = 0x0C04378C;

// Every function here keeps only its return address on the stack around its calls.
constexpr uint32_t kReturnAddressBytes = 4;

}  // namespace

// Clears the task state and the scheduler words.
void task_state_reset() {
    {
        GuestFrame frame(kReturnAddressBytes);
        call_game<void>(kMemSetBytes, kTaskState, 0u, kTaskStateBytes);
    }
    store<uint32_t>(kCurrentScheduler, 0);
    store<uint32_t>(kPreviousScheduler, 0);
    store<uint32_t>(kTaskWord1EA0, 0);
}

// Resets the task state and creates the global manager with 8 slots; returns the manager.
uint32_t task_init_global_manager() {
    uint32_t manager;
    {
        GuestFrame frame(kReturnAddressBytes);
        call_game<void>(kTaskStateReset);
        manager = call_game<uint32_t>(kTaskManagerCreate, kGlobalTaskSlots);
    }
    store<uint32_t>(kGlobalManager, manager);
    return manager;
}

// Start-up step: interrupt callback set-up, then the memory initialisation (a tail jump with a zero argument).
uint32_t boot_init_stage() {
    {
        GuestFrame frame(kReturnAddressBytes);
        call_game<void>(kIrqInitLite);
    }
    return tail_call_game<uint32_t>(kMemoryInit, 0u);
}

// Creates a task on the global task manager. The original spills its arguments to its frame first.
uint32_t task_spawn_global(uint32_t entry, uint32_t a, uint32_t b) {
    {
        GuestFrame locals(12);
        store<uint32_t>(locals[0], entry);
        store<uint32_t>(locals[4], a);
        store<uint32_t>(locals[8], b);
    }
    // A tail jump: the task records its creator's return address.
    return tail_call_game<uint32_t>(kTaskCreate, load<uint32_t>(kGlobalManager), entry, a, b);
}

// Takes the first free task manager and prepares it: entry function, cleared task area and context, then a setjmp
// context of its own (c_setjmp records this function's registers, stack pointer and return address into it, so
// they are kept as in the original: r13 = 0 and r14 = the manager while it runs, the scratch registers as the
// original leaves them before the call). Interrupts are masked meanwhile. Returns the manager, or 0 when both are
// taken.
uint32_t task_manager_create(uint32_t entry) {
    Sh4Ctx& cpu = g_cpu;
    const uint32_t savedMask = interrupt_mask();
    GuestFrame frame(16);  // r14, r13, pr, then the saved interrupt mask
    store<uint32_t>(frame[12], cpu.r[14]);
    store<uint32_t>(frame[8], cpu.r[13]);
    store<uint32_t>(frame[4], cpu.pr);
    store<uint32_t>(frame[0], savedMask);
    set_interrupt_mask(15);
    LentRegister zero(13, 0);
    LentRegister manager(14, kTaskManagers);

    uint32_t index = 0;
    cpu.r[6] = kTaskManagerCount;
    for (;;) {
        cpu.r[5] = index;
        cpu.r[2] = load<uint32_t>(cpu.r[14]);
        if (cpu.r[2] == 0) break;
        cpu.r[2] = kTaskManagerBytes;
        cpu.r[5] = ++index;
        cpu.r[14] += kTaskManagerBytes;
        if (index >= kTaskManagerCount) break;
        loop_back_edge(0x0C043744);
    }
    if (index == kTaskManagerCount) {
        cpu.r[14] = 0;
    } else {
        const uint32_t base = cpu.r[14];
        store<uint32_t>(base + kManagerEntry, entry);
        store<uint32_t>(base + kManagerWord524, 0);
        store<uint32_t>(base + kManagerWord516, 0);
        call_game(kMemSetBytes, base + kManagerTasks, 0u, kManagerTasksBytes);
        call_game(kMemSetBytes, base + kManagerContext, 0u, kManagerContextBytes);
        cpu.r[2] = kMemSetBytes;  // the original's scratch registers when it calls c_setjmp, which saves them
        cpu.r[3] = kSetjmp;
        call_game_returning_to(kAfterSetjmp, kSetjmp, base + kManagerContext);
        cpu.r[2] = 1;
        store<uint32_t>(base, 1);
        cpu.r[4] = kManagersInUse;
        cpu.r[3] = load<uint32_t>(kManagersInUse) + 1;
        store<uint32_t>(kManagersInUse, cpu.r[3]);
    }
    // The scratch registers as the original's epilogue leaves them (a task created next records them).
    cpu.r[1] = 0xFFFFFF0F;
    cpu.r[2] = get_sr(&cpu) & cpu.r[1];
    set_interrupt_mask(load<uint32_t>(frame[0]));
    return cpu.r[14];
}

// Lets the other tasks run for one frame (task_sleep(1), a tail call).
uint32_t task_yield() { return tail_call_game<uint32_t>(kTaskSleep, 1u); }

// Runs one frame of the global task manager (a tail jump).
void task_manager_tick_global() { tail_call_game(kTaskManagerTick, load<uint32_t>(kGlobalManager)); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C043720, task_manager_create, game::engine::task_manager_create)
VS2_GAME_FUNCTION(0x0C043A28, task_yield, game::engine::task_yield)
VS2_GAME_FUNCTION(0x0C03F312, task_manager_tick_thunk, game::engine::task_manager_tick_global)
VS2_GAME_FUNCTION(0x0C03F2E4, task_init_global_manager, game::engine::task_init_global_manager)
VS2_GAME_FUNCTION(0x0C043700, engine_task_state_reset, game::engine::task_state_reset)
VS2_GAME_FUNCTION(0x0C04997A, engine_boot_init_stage, game::engine::boot_init_stage)
VS2_GAME_FUNCTION(0x0C03F2FA, task_spawn_global, game::engine::task_spawn_global)
