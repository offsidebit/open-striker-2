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

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F2E4, task_init_global_manager, game::engine::task_init_global_manager)
VS2_GAME_FUNCTION(0x0C043700, engine_task_state_reset, game::engine::task_state_reset)
VS2_GAME_FUNCTION(0x0C04997A, engine_boot_init_stage, game::engine::boot_init_stage)
VS2_GAME_FUNCTION(0x0C03F2FA, task_spawn_global, game::engine::task_spawn_global)
