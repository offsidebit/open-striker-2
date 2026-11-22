// Pose cell of a player, written to a byte for the caller.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::math {
namespace {

constexpr uint32_t kClassifyPoseFlags = 0x0C0E16C0;  // player_classify_pose_flags(side, &limit) -> cell, 0 none
constexpr uint32_t kPlayerTeam = 14;                 // s8 of the player record: team side
constexpr uint8_t kCellSkippedA = 1;                 // cells reported as 0
constexpr uint8_t kCellSkippedB = 5;

}  // namespace

// `player_slot` points to a word holding a player record. Classifies the pose of that player's team side
// (player_classify_pose_flags; its limit output goes to a local the function never reads) and stores the cell to
// the byte at `out` - except cells 1 and 5, which are stored as 0.
void pose_cell_store(uint32_t player_slot, uint32_t out) {
    GuestFrame frame(16);
    const uint32_t player = load<uint32_t>(player_slot);
    store<uint32_t>(frame[8], player);   // the original keeps the record pointer in its frame
    store<uint32_t>(frame[4], out);      // and the destination, which it reloads after the call
    uint32_t cell = call_game<uint32_t>(kClassifyPoseFlags, static_cast<uint32_t>(load<int8_t>(player + kPlayerTeam)),
                                        frame[0]);
    const uint8_t kind = static_cast<uint8_t>(cell);
    if (kind == kCellSkippedB || kind == kCellSkippedA) cell = 0;
    store<uint8_t>(load<uint32_t>(frame[4]), static_cast<uint8_t>(cell));
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0A471E, pose_cell_store, game::math::pose_cell_store)
