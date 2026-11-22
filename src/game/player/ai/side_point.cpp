// AI side point (the original's tentative name player_velocity_step does not match what the code does): writes a
// two-float point for a player. The first value is the team record's float +752; the second is the team's float
// +64 or +68 scaled by 3.31775975 or 2.44, picked by which of the masks of the player's table entry (44-byte
// entries at 0C192EC8, +28 / +32 / +36 / +40) meet the context object's mask word +64 and, in the paired cases, by
// the player's z against that value and the team's per-half flags (+58 when z is beyond it, else +59).
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextMask = 64;         // word
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextEntries = 92;      // per side: word index into kEntryTable
constexpr uint32_t kEntryTable = 0x0C192EC8;
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryMaskB = 28, kEntryMaskA = 32, kEntryMaskC = 36, kEntryMaskD = 40;
constexpr uint32_t kTeamWidthA = 64, kTeamWidthB = 68;  // floats
constexpr uint32_t kTeamFlagBeyond = 58, kTeamFlagWithin = 59;  // s8
constexpr uint32_t kTeamLineX = 752;          // float
constexpr uint32_t kPlayerTeam = 14;          // s8
constexpr uint32_t kPlayerZ = 1144;

constexpr float kFarScale = 0x1.a8ac5ap+1f;   // game value 3.31775975 (0x4054562D)
constexpr float kNearScale = 0x1.3851eap+1f;  // game value 2.43999982 (0x401C28F5)

// Whether both masks of the current table entry meet the context mask (all re-read, as the original does).
bool both_masks(uint32_t ctx, uint32_t indexRecord, uint32_t first, uint32_t second) {
    const uint32_t mask = load<uint32_t>(ctx + kContextMask);
    const uint32_t entry = kEntryTable + kEntrySize * load<uint32_t>(indexRecord);
    if ((load<uint32_t>(entry + first) & mask) == 0) return false;
    return (load<uint32_t>(entry + second) & mask) != 0;
}

bool one_mask(uint32_t ctx, uint32_t indexRecord, uint32_t which) {
    const uint32_t mask = load<uint32_t>(ctx + kContextMask);
    const uint32_t entry = kEntryTable + kEntrySize * load<uint32_t>(indexRecord);
    return (load<uint32_t>(entry + which) & mask) != 0;
}

}  // namespace

// ai_side_point @0C063534: stores the point for `player` into `out` (x +0, z +4).
void side_point(uint32_t out, uint32_t /*unused*/, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    const int32_t side = load<int8_t>(player + kPlayerTeam);
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * side);
    const uint32_t indexRecord = load<uint32_t>(ctx + kContextEntries + 4 * side);
    const float widthA = load<float>(team + kTeamWidthA);
    const float widthB = load<float>(team + kTeamWidthB);
    const float farB = widthB * kFarScale;
    const float farA = widthA * kFarScale;
    const float nearA = widthA * kNearScale;
    const float nearB = widthB * kNearScale;

    float value;
    if (both_masks(ctx, indexRecord, kEntryMaskA, kEntryMaskC) ||
        both_masks(ctx, indexRecord, kEntryMaskA, kEntryMaskD)) {
        const bool beyond = load<float>(player + kPlayerZ) > nearA;
        const int8_t flag = load<int8_t>(team + (beyond ? kTeamFlagBeyond : kTeamFlagWithin));
        value = flag == 1 ? nearA : farA;
    } else if (both_masks(ctx, indexRecord, kEntryMaskB, kEntryMaskC) ||
               both_masks(ctx, indexRecord, kEntryMaskB, kEntryMaskD)) {
        const bool beyond = load<float>(player + kPlayerZ) > nearB;
        const int8_t flag = load<int8_t>(team + (beyond ? kTeamFlagBeyond : kTeamFlagWithin));
        value = flag == 0 ? nearB : farB;
    } else if (one_mask(ctx, indexRecord, kEntryMaskA)) {
        value = farA;
    } else if (one_mask(ctx, indexRecord, kEntryMaskB)) {
        value = farB;
    } else {
        value = 0.0f;
    }
    store<float>(out, load<float>(team + kTeamLineX));
    store<float>(out + 4, value);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C063534, ai_side_point, game::player::side_point)
