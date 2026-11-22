// Gate on the player's current animation: for the animations 46..66 it tells whether the player is still early
// enough in the move (relative to the animation's peak time) for the caller to switch to another action.
#include "abi.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {

// 1 when the record's animation (+68, signed halfword) is one of 46..66 other than 49, 50, 54, 55, 59 and 60, and
// either its peak time (float +116 of the animation object, the context's objects table indexed by animation id)
// is below 12, or the record's animation time (+1184) has not passed half the peak, or it has not passed the peak
// plus 12 times the record's float +1192. 0 otherwise. The first argument is not used.
int32_t ai_anim_id_46_66_gate(uint32_t /*unused*/, uint32_t record, ContextPointer context) {
    constexpr uint32_t kAnimation = 68, kAnimationTime = 1184, kTimeScale = 1192;
    constexpr uint32_t kPeakTime = 116;
    constexpr int32_t kFirstAnimation = 46, kAnimationCount = 21;
    constexpr float kShortPeak = 12.0f;
    // The original's jump table: the animations whose entry leads straight to the "no" answer.
    constexpr bool kAlwaysNo[kAnimationCount] = {false, false, false, true,  true,  false, false,
                                                 false, true,  true,  false, false, false, true,
                                                 true,  false, false, false, false, false, false};
    const int16_t animation = load<int16_t>(record + kAnimation);
    // The object is fetched before the range test, so for any animation id.
    const uint32_t object = load<uint32_t>(context_word(context, kCtxObjects) + 4 * static_cast<uint32_t>(animation));
    const uint32_t index = static_cast<uint32_t>(animation - kFirstAnimation);
    if (index >= static_cast<uint32_t>(kAnimationCount) || kAlwaysNo[index]) return 0;

    const float peak = load<float>(object + kPeakTime);
    if (kShortPeak > peak) return 1;
    if (!(load<float>(record + kAnimationTime) > peak / 2.0f)) return 1;
    const float limit = kShortPeak * load<float>(record + kTimeScale) + load<float>(object + kPeakTime);
    return load<float>(record + kAnimationTime) > limit ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05DAEE, ai_anim_id_46_66_gate, game::player::ai_anim_id_46_66_gate)
