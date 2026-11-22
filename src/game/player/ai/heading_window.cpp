// Heading tests against an angular window seen from a point. The slot record (context +76, indexed by the player's
// s8 at +14) holds a base point (+64, +68, +72) and two side bytes (+58 used for positive z, +59 otherwise); the
// window spans two points derived from the base point with side-dependent scales (they look like goal posts, but
// that is a guess). The match context (r14) is a ContextPointer; its first word is the angle routine.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextSlots = 76;
constexpr uint32_t kPlayerSlot = 14;      // s8 in the player record
constexpr uint32_t kPlayerSub = 3328;     // word: sub-record
constexpr uint32_t kSubHeading = 124;     // s16 in the sub-record
constexpr uint32_t kSlotHeading = 88;     // s16 in the slot record
constexpr uint32_t kSlotSidePositive = 58;  // s8 used when z > 0
constexpr uint32_t kSlotSideOther = 59;
constexpr uint32_t kSlotPoint = 64;       // floats +64, +68, +72

constexpr uint32_t kClassifyPoint = 0x0C100564;  // player_classify_point(slot, x, z): one flag bit
constexpr uint32_t kInsideFlag = 0x4;

// |value| of a 16-bit difference, as an unsigned halfword.
uint32_t abs16(int32_t difference) { return static_cast<uint16_t>(difference >= 0 ? difference : -difference); }

}  // namespace

// ai_heading_in_target_window @0C09DF94: 1 when the player's heading points into the window seen from (x, z). When the point
// classifies as inside (flag 4), the test is instead that the slot's heading and the player's differ by less than
// 20479.
int32_t heading_in_target_window(uint32_t player, float x, float z, ContextPointer context) {
    constexpr int32_t kInsideTolerance = 20479;
    constexpr float kNearScale = 0x1.e47ae0p+1f;  // game value 3.78499985 (0x40723D70)
    constexpr float kSideScale = 52.375f;  // 0x42518000
    constexpr float kOtherScale = 0x1.747ae0p+5f;  // game value 46.5599976 (0x423A3D70)

    GuestFrame frame(36);  // two saved registers, four float registers, the return address and two local words
    const uint32_t slot =
        load<uint32_t>(context.address + kContextSlots + 4 * static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    const uint32_t sub = load<uint32_t>(player + kPlayerSub);
    if ((call_game<uint32_t>(kClassifyPoint, slot, x, z) & kInsideFlag) != 0) {
        const int32_t difference =
            static_cast<int16_t>(load<int16_t>(slot + kSlotHeading) - load<int16_t>(sub + kSubHeading));
        return static_cast<int32_t>(abs16(difference)) >= kInsideTolerance ? 0 : 1;
    }

    const int32_t side = load<int8_t>(slot + (z > 0.0f ? kSlotSidePositive : kSlotSideOther));
    const uint32_t point = slot + kSlotPoint;
    const float nearZ = load<float>(point) * kNearScale;
    const float farZ = load<float>(point + 4) * kNearScale;
    const float firstX = load<float>(point + 8) * (side == 1 ? kSideScale : kOtherScale);
    const float secondX = load<float>(point + 8) * (side != 0 ? kOtherScale : kSideScale);

    const uint32_t first = static_cast<uint16_t>(context_angle(context.address, firstX - x, farZ - z));
    const uint32_t second = static_cast<uint16_t>(context_angle(context.address, secondX - x, nearZ - z));

    // Middle of the window and half its width, both as 16-bit angles (the halving rounds toward zero).
    const int32_t span = static_cast<int16_t>(second - first);
    const uint32_t middle = static_cast<uint16_t>(((span + (span < 0 ? 1 : 0)) >> 1) + first);
    const int32_t halfWidth = static_cast<int32_t>(abs16(span)) >> 1;
    const int32_t offset = static_cast<int16_t>(middle - load<int16_t>(sub + kSubHeading));
    return halfWidth > static_cast<int32_t>(abs16(offset)) ? 1 : 0;
}

// 1 when the player's profile has bit 4 of its flags word (+180) and the heading the player's slot selects (by the
// sign of the player's float +1144) lies within 8191 units of the profile's heading half-word (+96); else 0.
int32_t heading_within_window(uint32_t player, ContextPointer context) {
    constexpr uint32_t kProfile = 3328;
    constexpr uint32_t kWindow = 8191;
    const uint32_t profile = load<uint32_t>(player + kProfile);
    if ((load<uint32_t>(profile + 180) & 0x10) == 0) return 0;
    const uint32_t slot = load<uint32_t>(context.address + 76 +
                                         static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 14))) * 4);
    const int32_t selector = load<float>(player + 1144) > 0.0f ? load<int8_t>(slot + 58) : load<int8_t>(slot + 59);
    const uint32_t heading = load<uint32_t>(slot + 80 + static_cast<uint32_t>(selector) * 4) + 32768u;
    const uint32_t profile_heading = static_cast<uint32_t>(load<int16_t>(profile + 96));
    const int32_t difference = static_cast<int16_t>((heading & 0xFFFF) - profile_heading);
    const uint32_t magnitude = (difference >= 0 ? difference : -difference) & 0xFFFF;
    return magnitude > kWindow ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09DF94, ai_heading_in_target_window, game::player::heading_in_target_window)
VS2_GAME_FUNCTION(0x0C0AE794, ai_heading_within_window, game::player::heading_within_window)
