// Pose and animation-index helpers of the player code: the heading
// offset of a player's anchor and the lookup of the two animation indices a player takes from the pose table.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCopyPoseAnimation = 0x0C0E0106;  // player_copy_pose_animation(player, flag)

}  // namespace

// Moves the player's two position floats (+1136, +1144) to the position of the linked player (the player-array entry
// numbered by the team record's word +500) plus the heading vector of that player's 16-bit angle (+44, plus 0x4600)
// scaled by 0.6. The angle as given is also stored, masked to 16 bits, into the player's own +44.
void player_follow_heading(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamRecord = 0xD00, kTeamLinkIndex = 500;
    constexpr uint32_t kAngle = 44, kPosX = 1136, kPosZ = 1144;
    constexpr uint32_t kAngleBias = 0x4600;
    constexpr uint32_t kFrameBytes = 12;
    const float kScale = float_from_bits(0x3F199999);  // 0.6 (the game's constant is one bit below 0.6f)
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kTeamRecord);
    const uint32_t linked = ctx.player(load<int32_t>(team + kTeamLinkIndex));
    const uint32_t angle = load<uint32_t>(linked + kAngle) + kAngleBias;
    store<uint32_t>(frame[8], angle);
    store<uint32_t>(player + kAngle, load<uint32_t>(linked + kAngle) & 0xFFFF);
    store<uint32_t>(frame[8], angle & 0xFFFF);
    const math::SineCosine direction = math::fsca_sin_cos(angle & 0xFFFF);
    store<float>(frame[0], direction.sin);
    store<float>(frame[4], direction.cos);
    store<float>(frame[0], load<float>(frame[0]) * kScale);
    store<float>(frame[4], load<float>(frame[4]) * kScale);
    store<float>(player + kPosX, load<float>(linked + kPosX) + load<float>(frame[0]));
    store<float>(player + kPosZ, load<float>(linked + kPosZ) + load<float>(frame[4]));
}

// Per-frame lookup of the two animation indices of a player (stored as halfwords at +3340 and +3346). Unless the
// player is flagged (+83 bit 2) the 8-byte entries of the table at 0x0C16367C are searched for the player's id
// (+68); the first match supplies two kinds (bytes +6/+7) and two row numbers (halfwords +2/+4). A kind that equals
// the truncated height value (+1184 as an integer) and whose slot is not yet cleared (-1) fetches the new index
// from the 28-byte-stride pose table at 0x0C19443C, unless that index is 0xFFFF. When the player's side byte (+13)
// is zero the pose copy runs instead for a descriptor of type 79.
void player_lookup_pose_indices(uint32_t player, ContextPointer context) {
    constexpr uint32_t kSide = 13, kIndexRow = 16, kPoseSet = 18, kId = 68, kFlags = 83;
    constexpr uint32_t kHeight = 1184, kSlotFirst = 3340, kSlotSecond = 3346;
    constexpr uint32_t kFlagSkip = 0x04;
    constexpr uint32_t kDescriptorType = 17;
    constexpr int32_t kDescriptorKind = 79;
    constexpr uint32_t kPoseKinds = 0x0C16367C, kPoseTable = 0x0C19443C;
    constexpr uint32_t kKindEntrySize = 8, kPoseRowSize = 28, kSecondColumn = 28;
    constexpr uint16_t kNoIndex = 0xFFFF;
    constexpr uint32_t kFrameBytes = 32;
    const MatchContext ctx(context);
    const int32_t row_bytes = static_cast<int32_t>(load<int8_t>(player + kIndexRow)) * 2;
    const int32_t id = load<int16_t>(player + kId);
    const uint32_t wanted = op_ftrc(load<float>(player + kHeight));
    if ((load<uint8_t>(player + kFlags) & kFlagSkip) != 0) return;
    if (load<int8_t>(player + kSide) == 0) {
        const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * id);
        if (load<uint8_t>(object + kDescriptorType) != kDescriptorKind) return;
        tail_call_game<void>(kCopyPoseAnimation, player, 0u);
        return;
    }
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], static_cast<uint32_t>(row_bytes));
    for (uint32_t entry = kPoseKinds; load<int16_t>(entry) != -1; entry += kKindEntrySize) {
        if (load<int16_t>(entry) != id) continue;
        const uint32_t first_kind = load<uint8_t>(entry + 6);
        const int32_t second_kind = load<int8_t>(entry + 7);
        const int32_t first_slot = load<int16_t>(player + kSlotFirst);
        const int32_t second_slot = load<int16_t>(player + kSlotSecond);
        store<uint32_t>(frame[4], first_kind);
        const uint32_t set = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPoseSet))) << 2;
        if (first_kind != 0 && load<uint32_t>(frame[4]) == (wanted & 0xFFFF) && first_slot != -1) {
            const uint32_t row = kPoseTable + static_cast<uint32_t>(kPoseRowSize * (load<int16_t>(entry + 2) * 2));
            const uint32_t table = load<uint32_t>(row + set) + load<uint32_t>(frame[0]);
            const int16_t index = load<int16_t>(table);
            if (static_cast<uint16_t>(index) != kNoIndex) store<int16_t>(player + kSlotFirst, index);
        }
        const uint32_t second = second_kind & 0xFF;
        if (second == 0 || second != (wanted & 0xFFFF) || second_slot == -1) return;
        const uint32_t row = kPoseTable + static_cast<uint32_t>(kPoseRowSize * (load<int16_t>(entry + 4) * 2));
        const uint32_t table = load<uint32_t>(row + set + kSecondColumn) + load<uint32_t>(frame[0]);
        const int16_t index = load<int16_t>(table);
        if (static_cast<uint16_t>(index) != kNoIndex) store<int16_t>(player + kSlotSecond, index);
        return;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BC1E4, player_follow_heading, game::player::player_follow_heading)
VS2_GAME_FUNCTION(0x0C0DFFE8, player_lookup_pose_indices, game::player::player_lookup_pose_indices)
