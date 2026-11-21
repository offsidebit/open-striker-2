// Resets of player sub-states (pass target, timers, flag blocks) and a few tests on the player's state byte and flags.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = 0xD00;  // pointer to the team record in the player/match record
constexpr uint32_t kStateByte = 0x2FE;    // byte in the team record
constexpr uint8_t kStateKinds[] = {1, 24, 26};
constexpr uint32_t kFlagsWord = 0x18;     // word whose bits 10 and 11 are tested

}  // namespace

// True when the state byte of the team record (+0xD00 -> +0x2FE) is 1, 0x18 or 0x1A. The meaning of those states is
// not known.
bool state_is_special(uint32_t record) {
    const uint32_t team = load<uint32_t>(record + kTeamPointer);
    const uint8_t state = load<uint8_t>(team + kStateByte);
    for (const uint8_t kind : kStateKinds) {
        if (state == kind) return true;
    }
    return false;
}

// True when bit 10 of the flags word at +0x18 is set and bit 11 is clear.
bool flags_bit10_without_bit11(uint32_t record) {
    const uint32_t flags = load<uint32_t>(record + kFlagsWord);
    if (((flags >> 10) & 1) == 0) return false;
    return ((flags >> 11) & 1) == 0;
}

// Clears the byte at +0xF; when the byte at +0xE is at least 2 it is lowered by 2.
void clear_pending_role(uint32_t record) {
    store<uint8_t>(record + 0xF, 0);
    const int8_t level = load<int8_t>(record + 0xE);
    if (level != 0 && level >= 2) store<uint8_t>(record + 0xE, static_cast<uint8_t>(level - 2));
}

// Forgets the pass target: indices at +0x1C and +0x20 become -1, the words +0x24..+0x30 and the bytes +0x18, +0x68 and
// +0x339 become 0.
void clear_pass_state(uint32_t player) {
    constexpr uint32_t kTrailingByte = 0x339;
    store<uint32_t>(player + 0x24, 0);
    store<uint32_t>(player + 0x1C, 0xFFFFFFFF);
    store<uint32_t>(player + 0x20, 0xFFFFFFFF);
    store<uint32_t>(player + 0x28, 0);
    store<uint32_t>(player + 0x2C, 0);
    store<uint32_t>(player + 0x30, 0);
    store<uint8_t>(player + 0x18, 0);
    store<uint8_t>(player + 0x68, 0);
    store<uint8_t>(player + kTrailingByte, 0);
}

// Zeroes the eight bytes at +0x2D0..+0x2D7.
void clear_flags_0x2d0(uint32_t player) {
    constexpr uint32_t kFlagBlock = 0x2D0;
    constexpr uint32_t kFlagBlockSize = 8;
    for (uint32_t i = 0; i < kFlagBlockSize; ++i) store<uint8_t>(player + kFlagBlock + i, 0);
}

// Resets the counters at +0xA4, +0xA8, +0xAC, +0xB0 and +0xBC, sets the flag bytes +0xB4..+0xB6 and starts the timer
// at +0xB8 with 600.
void reset_state_600(uint32_t player) {
    constexpr uint32_t kTimerStart = 600;
    store<uint32_t>(player + 0xA4, 0);
    store<uint8_t>(player + 0xB6, 1);
    store<uint8_t>(player + 0xB5, 1);
    store<uint8_t>(player + 0xB4, 1);
    store<uint32_t>(player + 0xB8, kTimerStart);
    store<uint32_t>(player + 0xBC, 0);
    store<uint32_t>(player + 0xAC, 0);
    store<uint32_t>(player + 0xA8, 0);
    store<uint32_t>(player + 0xB0, 0);
}

// Puts the player's motion fields back to rest: floats +0x04..+0x58 and others to 0.0, the pair at +0x78/+0x7C to
// 11.3, the slot byte at +0xCF to 0xFF (no slot), the bytes at +0xA4/+0xA5 to 14. The stores appear in the order of the
// original, which is not address order.
void reset_motion(uint32_t player) {
    constexpr float kRestScale = 11.299999237060547f;
    constexpr uint8_t kNoSlot = 0xFF;
    store<float>(player + 0x54, 0.0f);
    store<float>(player + 0x58, 0.0f);
    store<float>(player + 0x50, 0.0f);
    store<float>(player + 0x4C, 0.0f);
    store<float>(player + 0x48, 0.0f);
    store<float>(player + 0x38, 0.0f);
    store<float>(player + 0x34, 0.0f);
    store<float>(player + 0x30, 0.0f);
    store<float>(player + 0x44, 0.0f);
    store<float>(player + 0x40, 0.0f);
    store<float>(player + 0x3C, 0.0f);
    store<float>(player + 0x2C, 0.0f);
    store<float>(player + 0x28, 0.0f);
    store<float>(player + 0x24, 0.0f);
    store<float>(player + 0x20, 0.0f);
    store<float>(player + 0x1C, 0.0f);
    store<float>(player + 0x18, 0.0f);
    store<float>(player + 0x14, 0.0f);
    store<float>(player + 0x10, 0.0f);
    store<float>(player + 0xC, 0.0f);
    store<float>(player + 0x8, 0.0f);
    store<float>(player + 0x4, 0.0f);
    store<float>(player + 0x0, 0.0f);
    store<uint8_t>(player + 0x5E, 0);
    store<uint8_t>(player + 0x5D, 0);
    store<uint8_t>(player + 0x5C, 0);
    store<uint16_t>(player + 0x64, 0);
    store<uint8_t>(player + 0x5F, 0);
    store<uint32_t>(player + 0x60, 0);
    store<float>(player + 0x68, 0.0f);
    store<float>(player + 0x74, 0.0f);
    store<float>(player + 0x70, 0.0f);
    store<float>(player + 0x6C, 0.0f);
    store<uint8_t>(player + 0x66, 0);
    store<uint8_t>(player + 0xB1, 0);
    store<uint8_t>(player + 0xB0, 0);
    store<float>(player + 0x78, kRestScale);
    store<float>(player + 0x7C, kRestScale);
    store<float>(player + 0x80, 0.0f);
    store<uint8_t>(player + 0xCE, 0);
    store<uint32_t>(player + 0x8C, 0);
    store<uint8_t>(player + 0x84, 0);
    store<uint32_t>(player + 0x88, 0);
    store<uint8_t>(player + 0xCF, kNoSlot);
    store<float>(player + 0x9C, 0.0f);
    store<float>(player + 0x98, 0.0f);
    store<float>(player + 0x94, 0.0f);
    store<float>(player + 0x90, 0.0f);
    store<uint8_t>(player + 0xA5, 14);
    store<uint8_t>(player + 0xA4, 14);
    store<uint32_t>(player + 0xA8, 0);
    store<uint32_t>(player + 0xAC, 0);
    store<uint32_t>(player + 0xA0, 0);
    store<float>(player + 0xC0, 0.0f);
    store<float>(player + 0xBC, 0.0f);
    store<float>(player + 0xB8, 0.0f);
    store<float>(player + 0xB4, 0.0f);
    store<uint32_t>(player + 0xC4, 0);
    store<uint32_t>(player + 0xC8, 0);
    store<uint8_t>(player + 0xCC, 0);
    store<uint8_t>(player + 0xE8, 0);
    store<float>(player + 0xEC, 0.0f);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C076EDC, player_reset_motion, game::player::reset_motion)
VS2_GAME_FUNCTION(0x0C0E4C42, player_owner_action_is_special, game::player::state_is_special)
VS2_GAME_FUNCTION(0x0C0E4C66, player_test_flags_0x18, game::player::flags_bit10_without_bit11)
VS2_GAME_FUNCTION(0x0C0E5358, player_clear_pending_role, game::player::clear_pending_role)
VS2_GAME_FUNCTION(0x0C0E75AC, player_clear_pass_state, game::player::clear_pass_state)
VS2_GAME_FUNCTION(0x0C0FFB1E, player_clear_flags_0x2d0, game::player::clear_flags_0x2d0)
VS2_GAME_FUNCTION(0x0C0FFF7C, player_reset_state_600, game::player::reset_state_600)
