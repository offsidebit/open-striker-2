// The fast-ball gate of the per-player AI step (ai_select_and_run_action): whether a low-rated player switches his
// AI record to stage 7 because the ball is moving fast while play is running.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOtherPlayerLowerRating = 0x0C05BA00;  // ai_other_player_lower_profile(player) -> 1 when out-rated

// Player record.
constexpr uint32_t kPlayerSlot = 12;  // s8: slot in the team, compared with the world's selected slot
constexpr uint32_t kPlayerControlled = 13;  // s8: when zero, the side's controller byte +19 must be clear
constexpr uint32_t kPlayerSide = 14;  // s8: index into the context's controller table
constexpr uint32_t kPlayerAi = 3328;  // word: the AI record

// AI record.
constexpr uint32_t kAiStage = 24;  // u8: the AI's stage (the caller's prepare mode depends on it)
constexpr uint32_t kAiWord28 = 28;  // s32: a negative value lets stages other than 0 and 7 be replaced
constexpr uint32_t kAiHeading = 132;  // s16: heading compared with the ball's
constexpr uint32_t kAiRating = 148;  // float

// Match context and the records it points to.
constexpr uint32_t kCtxWorld = 4;  // word: world record
constexpr uint32_t kCtxMatch = 8;  // word: match record
constexpr uint32_t kCtxControllers = 84;  // inline array, by side, of controller record pointers
constexpr uint32_t kControllerByte19 = 19;  // s8: non-zero refuses the switch for players with byte +13 clear
constexpr uint32_t kMatchState = 60;  // word: -2 while play is running
constexpr int32_t kStatePlayRunning = -2;
constexpr uint32_t kWorldWord24 = 24;  // word: zero refuses the switch
constexpr uint32_t kWorldBall = 14488;  // word: ball record (heading s16 +6, speed float +20)
constexpr uint32_t kWorldSelectedSlot = 14504;  // word: the selected slot
constexpr uint32_t kWorldFlag14680 = 14680;  // s8: non-zero skips the heading test
constexpr uint32_t kWorldSlotFlag = 15504;  // s8: 1 refuses the switch for the player in the selected slot
constexpr uint32_t kBallHeading = 6;  // s16
constexpr uint32_t kBallSpeed = 20;  // float, metres per second

constexpr uint8_t kStageFastBall = 7;
constexpr uint8_t kStageNone = 0;
constexpr int8_t kSlotFlagSet = 1;

constexpr float kRatingLimit = 10.0f;
constexpr float kFastBallSpeed = 0x1.bc71c4p+1f;  // game value 3.47222185 (0x405E38E2): 12.5 km/h
constexpr int32_t kHeadingTolerance = 4095;  // 1/16 turn: the ball must head at least this far off the AI's

// The original keeps these comparisons in fr2..fr4 and leaves them there; the caller goes on into the action
// pipeline, which reads fr4 (ai_pipeline_apply_action's kind-24 weight), so every write is mirrored where it
// happens. The loads are bit copies (fmov.s), like the original's.
void load_fr(int index, uint32_t address) { g_cpu.fr.u[index] = load<uint32_t>(address); }
void set_fr(int index, float value) { g_cpu.fr.f[index] = value; }

// fcmp/gt: false when either side is NaN.
bool rating_below_limit(uint32_t ai) {
    load_fr(3, ai + kAiRating);
    return g_cpu.fr.f[4] > g_cpu.fr.f[3];
}

}  // namespace

// Returns 1 - after storing stage 7 in the AI record unless it holds it already - when the player `player` may react
// to a fast ball, else 0. All of these must hold:
//  - a player whose 'controlled' byte +13 is clear needs his side's controller byte +19 clear;
//  - his AI rating is below 10, play is running (match state -2), `flag` (the action class the caller computed) is
//    non-zero and the world word +24 is set;
//  - (only reached when the rating is no longer below 10 at the second reading, which the first test excludes) the
//    world flag +14680 is set, or the ball heads at least 1/16 turn away from the AI's heading;
//  - no other player has a lower rating, and the player is not in the world's selected slot while its flag is 1;
//  - his AI stage is 0 or 7, or the AI word +28 is negative, and then the ball is moving at 12.5 km/h or more
//    (or its speed is NaN). Any other stage with a non-negative +28 returns 1 without the switch.
int32_t try_fast_ball_stage7(uint32_t /*slot: unused*/, uint32_t player, uint32_t flag, ContextPointer context) {
    GuestFrame frame(12);  // saved r13, r12 and pr
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const auto world = [&] { return load<uint32_t>(context.address + kCtxWorld); };

    if (load<int8_t>(player + kPlayerControlled) == 0) {
        const uint32_t side = signed_index(load<int8_t>(player + kPlayerSide));
        const uint32_t controller = load<uint32_t>(context.address + kCtxControllers + 4 * side);
        if (load<int8_t>(controller + kControllerByte19) != 0) return 0;
    }

    set_fr(4, kRatingLimit);
    if (!rating_below_limit(ai)) return 0;
    if (load<int32_t>(load<uint32_t>(context.address + kCtxMatch) + kMatchState) != kStatePlayRunning) return 0;
    if (static_cast<uint8_t>(flag) == 0) return 0;
    if (load<uint32_t>(world() + kWorldWord24) == 0) return 0;

    // The original reads the rating a second time; the heading test below is only reached when that reading fails.
    if (!rating_below_limit(ai)) {
        if (load<int8_t>(world() + kWorldFlag14680) == 0) {
            const uint32_t ball = load<uint32_t>(world() + kWorldBall);
            const int16_t offset =
                static_cast<int16_t>(load<int16_t>(ball + kBallHeading) - load<int16_t>(ai + kAiHeading));
            const int32_t distance = static_cast<uint16_t>(offset >= 0 ? offset : -offset);
            if (distance < kHeadingTolerance) return 0;
        }
    }

    if (call_game<int32_t>(kOtherPlayerLowerRating, player) != 0) return 0;

    const uint32_t worldRecord = world();
    if (load<int32_t>(worldRecord + kWorldSelectedSlot) == load<int8_t>(player + kPlayerSlot) &&
        load<int8_t>(worldRecord + kWorldSlotFlag) == kSlotFlagSet) {
        return 0;
    }

    const uint8_t stage = load<uint8_t>(ai + kAiStage);
    if (stage == kStageFastBall || stage == kStageNone || load<int32_t>(ai + kAiWord28) < 0) {
        const uint32_t ball = load<uint32_t>(world() + kWorldBall);
        set_fr(3, kFastBallSpeed);
        load_fr(2, ball + kBallSpeed);
        if (g_cpu.fr.f[3] > g_cpu.fr.f[2]) return 0;
        if (load<uint8_t>(ai + kAiStage) != kStageFastBall) store<uint8_t>(ai + kAiStage, kStageFastBall);
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05B7C2, ai_try_fast_ball_stage7, game::player::try_fast_ball_stage7)
