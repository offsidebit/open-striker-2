// Releasing the context mode flag and starting a state once for a player.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEnterStateFunction = refs::kEnterState;

}  // namespace

// Mode word (+0x4C of the context's +8 record): when the player's id byte (+0x0C) matches it, it is reset to -2 if
// that id also equals the record's +0x3C, otherwise it takes the +0x3C value. `flag` of zero skips this. Always
// clears the byte at +0x2F4 of the record the player points to at +0xD00.
void set_mode_flag(uint32_t player, uint32_t flag, ContextPointer context) {
    constexpr uint32_t kModeOffset = 0x4C;
    constexpr uint32_t kReferenceOffset = 0x3C;
    if (flag != 0) {
        const uint32_t id = static_cast<uint32_t>(load<int8_t>(player + 0x0C));
        const uint32_t record = load<uint32_t>(context.address + 8);
        if (load<uint32_t>(record + kModeOffset) == id) {
            const uint32_t again = load<uint32_t>(context.address + 8);
            if (load<uint32_t>(again + kReferenceOffset) == id) {
                store<uint32_t>(again + kModeOffset, 0xFFFFFFFEu);
            } else {
                const uint32_t third = load<uint32_t>(context.address + 8);
                store<uint32_t>(third + kModeOffset, load<uint32_t>(third + kReferenceOffset));
            }
        }
    }
    store<uint8_t>(Player(player).team() + 0x2F4, 0);
}

// Starts a state for the player from a record, once: nothing happens when the byte at +0xCC is 1 or the byte at +0xCD
// is 0. The state argument is chosen by the byte at +0xCD (1: record +0x28 with code 125; 4: table lookup with code
// 90; otherwise the same lookup with code 85). Marks +0xCC and returns 1 when it started.
uint32_t start_state_once(uint32_t player, uint32_t record, ContextPointer context) {
    GuestFrame frame(20);  // saved r10..r13 and pr
    if (load<uint8_t>(player + 204) == 1) return 0;
    if (load<uint8_t>(player + 205) == 0) return 0;
    uint32_t code = 85;
    uint32_t argument;
    if (load<uint8_t>(player + 205) == 1) {
        code = 125;
        argument = load<uint32_t>(record + 40);
    } else {
        if (load<uint8_t>(player + 205) == 4) code = 90;
        const int32_t index = load<int8_t>(record + 12);
        argument = load<uint32_t>(load<uint32_t>(context.address + 40) + 408 + 4 * static_cast<uint32_t>(index));
    }
    call_game<void>(kEnterStateFunction, player, record, argument, code);
    store<uint8_t>(player + 204, 1);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0702D4, ai_release_mode_flag, game::player::set_mode_flag)
VS2_GAME_FUNCTION(0x0C060F44, ai_start_state_once, game::player::start_state_once)
