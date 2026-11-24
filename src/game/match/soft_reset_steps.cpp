// Game phase 11 (soft reset; handler table 0C135208, scene_soft_reset_step_dispatch), run on the match controller:
// the screen fades to black over 16 frames, then the reset request 0C1A0914 is raised.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPhaseStep = 0x06;   // s16 in the match state
constexpr uint32_t kStepTimer = 0x18;   // s32 in the match state

}  // namespace

// Step 0: clears the step's timer and moves to step 1.
void soft_reset_begin(ContextPointer context) {
    store<int32_t>(MatchContext(context).match_state() + kStepTimer, 0);
    store<int16_t>(MatchContext(context).match_state() + kPhaseStep, 1);
}

// Step 1: draws the fade quad (sprite 17856 from (-1, -1), 81 x 61 units) with opacity (timer^2 / 16) / 16 and
// counts the timer up; once the timer was past 16, raises the reset request.
void soft_reset_fade_step(ContextPointer context) {
    constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
    constexpr uint32_t kResetRequest = 0x0C1A0914;      // u8
    constexpr int32_t kQuadSprite = 17856;
    constexpr float kFadeSteps = 16.0f, kQuadOrigin = -1.0f, kQuadWidth = 81.0f, kQuadHeight = 61.0f;
    constexpr float kQuadDepth = 0x1.003ee8p-9f;        // 0.001955 as the game stores it (0x3B001F74)
    constexpr int32_t kFadeFrames = 16;
    SavedMacl savedMacl;     // the original saves MACL around its squaring
    {
        GuestFrame frame(16);    // saved fr15, pr and MACL; the state record
        const uint32_t record = MatchContext(context).match_state();
        store<uint32_t>(frame[0], record);
        const uint32_t timer = load<uint32_t>(record + kStepTimer);
        const float squared = static_cast<float>(static_cast<int32_t>(multiply_32(timer, timer)));
        const float opacity = squared / kFadeSteps / kFadeSteps;
        call_game(kDrawSpriteAlpha, kQuadSprite, kQuadOrigin, kQuadOrigin, kQuadWidth, kQuadHeight, kQuadDepth,
                  opacity);
    }
    const uint32_t record = MatchContext(context).match_state();
    const int32_t timer = load<int32_t>(record + kStepTimer);
    store<uint32_t>(record + kStepTimer, static_cast<uint32_t>(timer) + 1);
    if (timer > kFadeFrames) store<uint8_t>(kResetRequest, 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A8344, scene_soft_reset_begin, game::match::soft_reset_begin)
VS2_GAME_FUNCTION(0x0C0A83A0, scene_soft_reset_fade_step, game::match::soft_reset_fade_step)
