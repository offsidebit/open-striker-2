// Shot aim adjusted for the post of a post-relative shot.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Fills the shot record's lateral aim (+36) from the post aim of the player (shot_post_aim, kind 6) and shifts it by
// the sideways reach of the player's team: the sine of the difference of the team's two angle halfwords (+640 and +244)
// times the team record's value +72 scaled by 1.5. The shift is dropped when the team's animation block (+628) holds
// kind byte 15 at +16 or 54 at +17. When the player has no post aim the record's word +92 is cleared instead and the
// answer is 1; the answer is 0 otherwise.
int32_t shot_apply_post_aim(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPostAim = 0x0C0F602E;  // (player, kind, &aim) -> 1 when written
    constexpr uint32_t kCtxSlotRecords = 76;
    constexpr uint32_t kPlayerSlot = 14, kPlayerTeamRecord = 3328;
    constexpr uint32_t kTeamBlock = 628, kTeamAngleA = 244, kTeamAngleB = 640, kSlotReach = 72;
    constexpr uint32_t kBlockKindA = 16, kBlockKindB = 17;
    constexpr uint32_t kRecordAim = 36, kRecordPostFlag = 92;
    constexpr uint32_t kFrameBytes = 40;  // seven saved words and 12 bytes of locals
    constexpr uint32_t kAimSlot = 0, kSineSlot = 4, kCosineSlot = 8;
    constexpr uint32_t kPostKind = 6;
    constexpr uint8_t kBlockNoShiftA = 15, kBlockNoShiftB = 54;
    const float kReachScale = float_from_bits(0x3FC00000);  // 1.5
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t block = load<uint32_t>(team + kTeamBlock);
    store<float>(frame[kAimSlot], 0.0f);
    const int32_t angleDifference = load<int16_t>(team + kTeamAngleB) - load<int16_t>(team + kTeamAngleA);
    const uint32_t slotIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * slotIndex);
    const float reach = load<float>(slot + kSlotReach) * kReachScale;
    const math::SineCosine direction = math::fsca_sin_cos(static_cast<uint16_t>(angleDifference));
    store<float>(frame[kSineSlot], direction.sin);
    store<float>(frame[kCosineSlot], direction.cos);
    float shift = load<float>(frame[kSineSlot]) * reach;

    int32_t noPostAim = 0;
    if (call_game<int32_t>(kPostAim, player, kPostKind, frame[kAimSlot]) == 1) {
        store<float>(record + kRecordAim, load<float>(frame[kAimSlot]));
    } else {
        store<uint32_t>(record + kRecordPostFlag, 0);
        noPostAim = 1;
    }
    if (load<uint8_t>(block + kBlockKindA) == kBlockNoShiftA || load<uint8_t>(block + kBlockKindB) == kBlockNoShiftB) {
        shift = 0.0f;
    }
    store<float>(record + kRecordAim, load<float>(record + kRecordAim) - shift);
    return noPostAim;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F5F84, shot_apply_post_aim, game::player::shot_apply_post_aim)
