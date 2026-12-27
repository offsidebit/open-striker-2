// The state the menu screens share: 20 bytes of game memory at 0C2DB4A0, just before the saved settings.
//
// The structure lies over the game's own memory, so code that uses it and code that works with addresses see the same
// data. Once nothing reaches it by address, it can move to a host object.
#pragma once
#include <cstddef>
#include <cstdint>

#include "abi.h"

namespace vs2::game::menu {

inline constexpr uint32_t kStateAddress = 0x0C2DB4A0;

struct __attribute__((may_alias)) State {
    static constexpr bool kInGameMemory = true;   // abi.h: passed by reference, never copied

    int8_t cursor[2];      // +0   [0]: the selected row or entry. [1]: the main menu's second panel and the title row of
                           //      an options page. On the save selection, the cursor of each port.
    int8_t portState[2];   // +2   save selection, per port: 0 choosing, 1 ready, 2 waiting for its pad
    int32_t musicEntry;    // +4   sound options: the music track to try (0..64)
    int32_t effectEntry;   // +8   sound options: the sound effect to try (0..61)
    int32_t voiceEntry;    // +12  sound options: the voice to try (0..128)
    uint32_t heldFrames;   // +16  frames a direction has been held (auto-repeat)
};
static_assert(sizeof(State) == 20);
static_assert(offsetof(State, portState) == 2 && offsetof(State, musicEntry) == 4);
static_assert(offsetof(State, heldFrames) == 16);

inline State& state() { return in_game_memory<State>(kStateAddress); }

}  // namespace vs2::game::menu
