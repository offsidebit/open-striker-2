// Contact classification of the player code.
#include <cmath>

#include "abi.h"
#include "camera/camera_record.h"
#include "engine/functions.h"
#include "guest.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerTeamRecord = 3328;
constexpr uint32_t kPlayerPositionX = 1136, kPlayerPositionZ = 1144;
constexpr uint32_t kPlayerSlotIndex = 14;        // s8: index into the match context's slot-record table at +76
constexpr uint32_t kCtxSlotRecords = 76;

}  // namespace

// Classifies how the player stands to the ball at its slot: 0 = not in reach, 1 and 2 two kinds of contact. The
// player's float +1144 must be below 9.1 in magnitude; the slot record's pair (+752, +76) gives a lateral range 3 (or
// 5 when the first test fails) units wide that the player's +1136 is compared with to select byte +60 or +61 of the
// slot record, which has to be 2. With the first range the contact kind comes from the type byte (+16) of the
// team's record +628 (1 or 2 give 1, 7 asks player_anim_is_kick, anything else gives 2); with the second range the
// result also depends on how fast the player turns, and the difference of the team's halfwords +124/+244 has to be
// below 8191 in either case.
int32_t player_classify_contact(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamTurnA = 244, kTeamTurnB = 124, kTeamRecord = 628;
    constexpr uint32_t kSlotRange = 752, kSlotScale = 76, kSlotModeA = 60, kSlotModeB = 61;
    constexpr uint32_t kRecordType = 16;
    constexpr int32_t kTurnLimit = 8191;
    const float kSidewaysLimit = float_from_bits(0x41119999);  // 9.1
    const float kRangeA = float_from_bits(0x40400000), kRangeB = float_from_bits(0x40A00000);
    const float kSpeedBoundary = float_from_bits(0x40723D70);  // 3.785
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t slot =
        load<uint32_t>(context.address + kCtxSlotRecords +
                       4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlotIndex))));
    const uint32_t record = load<uint32_t>(team + kTeamRecord);
    const int32_t turn = static_cast<int16_t>(load<int16_t>(team + kTeamTurnB) - load<int16_t>(team + kTeamTurnA));
    const uint32_t turn_size = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
    const auto in_range = [&](float range) {
        const float reach = load<float>(slot + kSlotRange) + load<float>(slot + kSlotScale) * range;
        return load<int8_t>(slot + (load<float>(player + kPlayerPositionX) > reach ? kSlotModeA : kSlotModeB));
    };
    if (!(kSidewaysLimit > std::fabs(load<float>(player + kPlayerPositionZ)))) return 0;
    if (in_range(kRangeA) == 2) {
        if (static_cast<int32_t>(turn_size) >= kTurnLimit) return 1;
        switch (load<uint8_t>(record + kRecordType)) {
            case 1:
            case 2: return 1;
            case 7: return call::player_anim_is_kick(player) != 0 ? 2 : 1;
            default: return 2;
        }
    }
    if (!(kSidewaysLimit > std::fabs(load<float>(player + kPlayerPositionZ)))) return 0;
    if (in_range(kRangeB) != 2) return 0;
    if (static_cast<int32_t>(turn_size) >= kTurnLimit) return 0;
    if (load<float>(player + kPlayerPositionZ) > kSpeedBoundary) {
        if (static_cast<int8_t>(static_cast<int32_t>(call::player_is_turning_fast(player))) == 0) return 0;
    }
    if (kSpeedBoundary > load<float>(player + kPlayerPositionZ)) {
        if (static_cast<int8_t>(static_cast<int32_t>(call::player_is_turning_fast(player))) == 1) return 0;
    }
    return call::player_anim_is_kick(player) != 0 ? 2 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BB166, player_classify_contact, game::player::player_classify_contact)
