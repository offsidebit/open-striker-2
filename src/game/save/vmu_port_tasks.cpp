// The start of the VMU port tasks: clears the per-port words and the slot records, fills the eight task stacks with
// their marker bytes, creates the global task manager and spawns one scan task per port selected by a bit mask.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/functions.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortWords = 0x0C1B2530, kPortCount = 8;   // eight words, one per port
constexpr uint32_t kSlotRecords = 0x0C1B2550;                  // cleared with the first stack's 1 KB
constexpr uint32_t kStackBytes = 1024;
constexpr uint32_t kMemSet = 0x0C03CE68;                       // mem_set_bytes(destination, value, bytes)
constexpr uint32_t kTaskInit = 0x0C03F2E4;                     // task_init_global_manager() -> 0 on failure
constexpr uint32_t kTaskSpawn = 0x0C03F2FA;                    // task_spawn_global(entry, stack, bytes)
constexpr uint32_t kTaskInitReturn = 0x0C0327DE;

struct PortTask {
    uint32_t stack, marker, entry, spawnReturn;
};

// The eight stacks (the first is the slot record table, filled with 0 instead of a marker), their scan entries
// (vmu_port_server_0 .. vmu_port_server_7, one body entered at +0 .. +28) and the addresses the spawn calls return to.
constexpr PortTask kTasks[kPortCount] = {
    {0x0C1B2950, 48, 0x0C0328B0, 0x0C032828}, {0x0C1B2D50, 49, 0x0C0328B4, 0x0C032836},
    {0x0C1B3150, 50, 0x0C0328B8, 0x0C032844}, {0x0C1B3550, 51, 0x0C0328BC, 0x0C032852},
    {0x0C1B3950, 52, 0x0C0328C0, 0x0C032860}, {0x0C1B3D50, 53, 0x0C0328C4, 0x0C03286E},
    {0x0C1B4150, 54, 0x0C0328C8, 0x0C03287C}, {0x0C1B4550, 55, 0x0C0328CC, 0x0C03288A},
};

}  // namespace

// vmu_port_tasks_start @0C03276C: `ports` is the mask of the ports to start (bit n = port n). Returns 0, or -1 when
// the task manager cannot be created. The original keeps 0, the mask, mem_set_bytes' address (task_spawn_global's
// from the spawn calls on) and 1024 in r11, r12, r13 and r14 through its calls, and the task routines save those
// registers into the context they create, so they are lent here.
uint32_t vmu_port_tasks_start(uint32_t ports) {
    GuestFrame frame(20);   // r11..r14 and pr
    // The prologue's saved registers: the tasks created below copy the stack words above their own frame.
    store<uint32_t>(frame[16], g_cpu.r[14]);
    store<uint32_t>(frame[12], g_cpu.r[13]);
    store<uint32_t>(frame[8], g_cpu.r[12]);
    store<uint32_t>(frame[4], g_cpu.r[11]);
    store<uint32_t>(frame[0], g_cpu.pr);
    const LentRegister zero(11, 0), mask(12, ports), setter(13, kMemSet), bytes(14, kStackBytes);
    for (uint32_t port = 0; port < kPortCount; ++port) store<uint32_t>(kPortWords + 4 * port, 0);
    call::mem_set_bytes(kSlotRecords, 0u, kStackBytes);
    for (const PortTask& task : kTasks) call::mem_set_bytes(task.stack, task.marker, kStackBytes);
    if (call_game_returning_to<uint32_t>(kTaskInitReturn, kTaskInit) == 0) return static_cast<uint32_t>(-1);
    g_cpu.r[13] = kTaskSpawn;
    for (uint32_t port = 0; port < kPortCount; ++port) {
        if ((ports & (1u << port)) == 0) continue;
        const PortTask& task = kTasks[port];
        call_game_returning_to(task.spawnReturn, kTaskSpawn, task.entry, task.stack, kStackBytes);
    }
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C03276C, vmu_port_tasks_start, game::save::vmu_port_tasks_start)
