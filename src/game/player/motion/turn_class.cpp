// Classifying a player's turn by how far the timer owner's heading is from a half turn.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTurnLimitNearCorner = 0x0C079298;  // player_turn_limit_near_corner(player, limit; x, z)

constexpr uint32_t kContextTimer = 8;      // context word: the timer record; its word +60 is the owner's slot
constexpr uint32_t kTimerOwnerSlot = 60;
constexpr uint32_t kContextPlayers = 196;  // context: player records per slot
constexpr uint32_t kPlayerHeadingRecord = 3328;  // word in the owner: record whose s16 +640 is the heading
constexpr uint32_t kHeading = 640;

// Player record.
constexpr uint32_t kTurnClass = 164;       // s8: 0, 1, 2; +3 for a negative difference
constexpr uint32_t kTurnState = 165;       // s8
constexpr uint32_t kTurnStateWord = 160;   // word
constexpr uint32_t kTargetX = 36, kTargetZ = 44;   // floats

constexpr int32_t kHalfTurn = 32768;
constexpr int32_t kSmallTurn = 2730;       // about 15 degrees
constexpr int32_t kLargeTurn = 30038;      // about 165 degrees
constexpr int8_t kNegativeClasses = 3;
constexpr uint8_t kStateSixA = 6, kStateSixB = 8;
constexpr uint32_t kStateWordSpecial = 137, kStateWordNormal = 110;

}  // namespace

// player_turn_class_from_heading_delta @0C0791DC: the difference d between the owner's heading and a half turn
// gives the class (|d| below kSmallTurn: 0, from kLargeTurn: 2, else 1, plus 3 when d is negative) and the turn
// limit handed on (kSmallTurn for class 1, else 0, negated with d). Returns player_turn_limit_near_corner's result.
uint32_t turn_class_from_heading_delta(uint32_t player, ContextPointer context) {
    GuestFrame frame(12);   // r13, pr and the state byte kept at frame[0]
    const uint32_t slot = load<uint32_t>(load<uint32_t>(context.address + kContextTimer) + kTimerOwnerSlot);
    const uint32_t owner = load<uint32_t>(context.address + kContextPlayers + 4 * slot);
    const uint32_t headingRecord = load<uint32_t>(owner + kPlayerHeadingRecord);
    const int32_t difference = static_cast<int16_t>(load<int16_t>(headingRecord + kHeading) - kHalfTurn);
    const int32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    store<int8_t>(frame[0], load<int8_t>(player + kTurnState));

    int32_t limit = 0;
    if (magnitude < kSmallTurn) {
        store<int8_t>(player + kTurnClass, 0);
    } else if (magnitude < kLargeTurn) {
        limit = kSmallTurn;
        store<int8_t>(player + kTurnClass, 1);
    } else {
        store<int8_t>(player + kTurnClass, 2);
    }
    if (difference < 0) {
        limit = -limit;
        store<int8_t>(player + kTurnClass, static_cast<int8_t>(load<int8_t>(player + kTurnClass) + kNegativeClasses));
    }

    const uint8_t state = load<uint8_t>(frame[0]);
    const bool special = state == kStateSixA || state == kStateSixB;
    store<uint32_t>(player + kTurnStateWord, special ? kStateWordSpecial : kStateWordNormal);
    return call_game<uint32_t>(kTurnLimitNearCorner, player, limit, load<float>(player + kTargetX),
                               load<float>(player + kTargetZ));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0791DC, player_turn_class_from_heading_delta, game::player::turn_class_from_heading_delta)
