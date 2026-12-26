// Classifying a player's turn by how far the timer owner's heading is from a half turn.
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextTimer = 8;      // context word: the timer record; its word +60 is the owner's slot
constexpr uint32_t kTimerOwnerSlot = 60;
constexpr uint32_t kContextPlayers = 196;  // context: player records per slot
constexpr uint32_t kPlayerHeadingRecord = 3328;  // word in the owner: record whose s16 +640 is the heading
constexpr uint32_t kHeading = 640;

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
    camera::CameraRecord& cam = camera::camera_record(player);
    const uint32_t slot = load<uint32_t>(load<uint32_t>(context.address + kContextTimer) + kTimerOwnerSlot);
    const uint32_t owner = load<uint32_t>(context.address + kContextPlayers + 4 * slot);
    const uint32_t headingRecord = load<uint32_t>(owner + kPlayerHeadingRecord);
    const int32_t difference = static_cast<int16_t>(load<int16_t>(headingRecord + kHeading) - kHalfTurn);
    const int32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    const int8_t turnState = cam.appliedTurnMode;

    int32_t limit = 0;
    if (magnitude < kSmallTurn) {
        cam.turnMode = 0;
    } else if (magnitude < kLargeTurn) {
        limit = kSmallTurn;
        cam.turnMode = 1;
    } else {
        cam.turnMode = 2;
    }
    if (difference < 0) {
        limit = -limit;
        cam.turnMode = static_cast<int8_t>(cam.turnMode + kNegativeClasses);
    }

    const uint8_t state = static_cast<uint8_t>(turnState);
    const bool special = state == kStateSixA || state == kStateSixB;
    cam.turnTimer = special ? kStateWordSpecial : kStateWordNormal;
    return static_cast<uint32_t>(call::player_turn_limit_near_corner(player, limit, cam.lookAtTarget.x,
                               cam.lookAtTarget.z));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0791DC, player_turn_class_from_heading_delta, game::player::turn_class_from_heading_delta)
