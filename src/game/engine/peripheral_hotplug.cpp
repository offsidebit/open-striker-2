// Peripheral hot-plug: once per frame, compare the set of ready peripheral ports with the
// previous frame's and tell the memory-card layer about cards that appeared or went away.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kHotplugEnabled = 0x0C18A584;   // word: nonzero once the card layer is set up
constexpr uint32_t kUseSlotOperation = 0x0C1AB6A8;  // word: selects the "card connected" handler below
constexpr uint32_t kPreviousPorts = 0x0C1AB698;     // ready-port mask of the previous frame
constexpr uint32_t kCurrentPorts = 0x0C1AB69C;      // ready-port mask of this frame
constexpr uint32_t kPendingConnect = 0x0C1AB6A0;    // connected ports whose handler waits for a free slot
constexpr uint32_t kPendingDisconnect = 0x0C1AB6A4; // removed ports whose callback waits for a free slot

constexpr uint32_t kPortTasksStep = 0x0C0328AA;     // thunk to 0c03f312: runs the port tasks for a frame
constexpr uint32_t kReadyPortsMask = 0x0C0331E8;    // io_ports_ready_mask
constexpr uint32_t kSlotBusy = 0x0C023004;          // ta_check_idle: 0 when the port's slot is free
constexpr uint32_t kBeginSlotOperation1 = 0x0C022A18;  // vmu_begin_operation_1(port)
constexpr uint32_t kConnectHandler = 0x0C022A54;       // alternative "card connected" handler(port)
constexpr uint32_t kExecCallback = 0x0C032B58;         // vmsfs_c_execcallback(port, event, 0)
constexpr int32_t kDisconnectEvent = 2;

constexpr int kPortCount = 8;
constexpr uint32_t kFrameBytes = 36;  // seven saved registers, pr and one local word

void set_bits(uint32_t address, uint32_t bits) { store<uint32_t>(address, load<uint32_t>(address) | bits); }
void clear_bits(uint32_t address, uint32_t bits) { store<uint32_t>(address, load<uint32_t>(address) & ~bits); }

}  // namespace

// An event on a port whose slot is busy is remembered in a pending mask and delivered on a later
// frame, as soon as the slot is free again.
void sys_peripheral_hotplug_poll() {
    if (load<uint32_t>(kHotplugEnabled) == 0) return;

    GuestFrame frame(kFrameBytes);
    const uint32_t on_connect = load<uint32_t>(kUseSlotOperation) != 0 ? kBeginSlotOperation1 : kConnectHandler;
    call_game(kPortTasksStep);

    store<uint32_t>(kPreviousPorts, load<uint32_t>(kCurrentPorts));
    store<uint32_t>(kCurrentPorts, call_game<uint32_t>(kReadyPortsMask));

    uint32_t free_slots = 0;
    for (int32_t port = 0; port < kPortCount; ++port) {
        if (call_game<int32_t>(kSlotBusy, port) == 0) free_slots |= 1u << port;
    }

    // Ports that are ready now and were not before: a card was inserted.
    uint32_t previous = load<uint32_t>(kPreviousPorts), current = load<uint32_t>(kCurrentPorts);
    const uint32_t connected = (previous ^ current) & current;
    for (int32_t port = 0; port < kPortCount; ++port) {
        const uint32_t bit = 1u << port;
        if (connected & bit) {
            if (free_slots & bit) {
                call_game(on_connect, port);
                clear_bits(kPendingConnect, bit);
            } else {
                set_bits(kPendingConnect, bit);
            }
        }
        if ((free_slots & bit) && (load<uint32_t>(kPendingConnect) & bit)) {
            call_game(on_connect, port);
            clear_bits(kPendingConnect, bit);
        }
    }

    // Ports that were ready and are not any more: the card was removed.
    previous = load<uint32_t>(kPreviousPorts);
    current = load<uint32_t>(kCurrentPorts);
    const uint32_t removed = (current ^ previous) & previous;
    for (int32_t port = 0; port < kPortCount; ++port) {
        const uint32_t bit = 1u << port;
        const bool slot_free = (bit & free_slots) != 0;
        if (removed & bit) {
            if (slot_free) {
                call_game(kExecCallback, port, kDisconnectEvent, 0);
                clear_bits(kPendingDisconnect, bit);
            } else {
                set_bits(kPendingDisconnect, bit);
            }
        }
        if (slot_free && (load<uint32_t>(kPendingDisconnect) & bit)) {
            call_game(kExecCallback, port, kDisconnectEvent, 0);
            clear_bits(kPendingDisconnect, bit);
        }
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0228D8, sys_peripheral_hotplug_poll, game::engine::sys_peripheral_hotplug_poll)
