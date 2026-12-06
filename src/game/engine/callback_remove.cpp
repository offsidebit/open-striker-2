// Removing a frame callback by its handle (the word callback_add returns, list << 16 | priority), with and without
// interrupts masked. The lists and the free list are the ones of engine/system.cpp and frame_callbacks.cpp.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCallbackHeads = 0x0C1AA948;     // one head word per list
constexpr uint32_t kCallbackFreeList = 0x0C1AA97C;  // word: first free node
constexpr uint32_t kNext = 4, kHandle = 12;         // node fields (16-byte nodes)
constexpr uint32_t kCallbackRemove = 0x0C02209C;    // util_cb_remove below

constexpr int32_t kNoPriority = -1;   // the handle's priority half is 0: not a handle callback_add returns
constexpr int32_t kNotFound = -2;

}  // namespace

// util_cb_remove: unlinks the node whose handle word equals `handle` from list `handle >> 16` and puts it at the
// head of the free list. Returns 0, -1 when the handle's priority is 0 or -2 when no node has it. The original's
// last test (tst r5,r5 on the node it found, or on 0) is left in T.
int32_t callback_remove(uint32_t handle) {
    if ((handle & 0xFFFF) == 0) {
        g_cpu.t = 1;
        return kNoPriority;
    }
    uint32_t link = kCallbackHeads + 4 * (handle >> 16);   // the word that points at the node
    uint32_t node;
    for (;;) {
        node = load<uint32_t>(link);
        if (node == 0) break;
        loop_back_edge(0x0C0220D0);
        if (load<uint32_t>(node + kHandle) == handle) break;
        link = node + kNext;
    }
    g_cpu.t = node == 0;
    if (node == 0) return kNotFound;
    store<uint32_t>(link, load<uint32_t>(node + kNext));
    store<uint32_t>(node + kNext, load<uint32_t>(kCallbackFreeList));
    store<uint32_t>(kCallbackFreeList, node);
    return 0;
}

// util_cb_remove_masked: util_cb_remove with the interrupt mask at 15, restored afterwards. Returns the status
// register it restores (the original leaves it in r0, overwriting the removal's result).
uint32_t callback_remove_masked(uint32_t handle) {
    GuestFrame frame(8);   // pr, and the saved interrupt mask at frame[0]
    store<uint32_t>(frame[4], g_cpu.pr);
    store<uint32_t>(frame[0], interrupt_mask());
    set_interrupt_mask(15);
    call_game(kCallbackRemove, handle);
    return set_interrupt_mask(load<uint32_t>(frame[0]) & 15);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02209C, util_cb_remove, game::engine::callback_remove)
VS2_GAME_FUNCTION(0x0C022368, util_cb_remove_masked, game::engine::callback_remove_masked)
