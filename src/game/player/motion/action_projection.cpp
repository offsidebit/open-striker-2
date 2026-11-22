// Where two players will be when their current actions play out (called by ai_kind4_target_search for a pass
// candidate). The acting player's AI record and the target player are handed in with a level (1 and up) and two
// output points.
//
// Each action is timed in animation frames: the player's frame (+1184) rounded up indexes a table of distances (8
// bytes a row) for the action's kind, and the frames still to go to the action's key frame - (key - frame) / rate,
// rounded up - give the moment the actions meet. For the acting player (an action of type 2 and kind 4, 5, 10 or 11)
// the level adds the animation's per-level distance (+36) and stretches the moment by the animation's loop length
// ((+96 - +92) / (+88 * the AI's rate +604)); kinds 10 and 11 add fixed steps from a second table for the first
// levels instead. For the target (an action of type 6 with kind 6, or type 10 with kind 42) the moment is turned
// back into his own frame: before his key frame the distance at that frame is subtracted, after it the loops he
// completes add the per-loop distance and the rest is looked up (frames 0..14 or 0..29, else no result).
//
// Both points are the players' positions moved along their headings (+44) by their distances. The result is 1
// when the points were computed, else 0 (and the outputs are untouched).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

// The acting player's distance tables (8-byte rows indexed by frame; the second word is the distance where noted).
constexpr uint32_t kKind4Distances = 0x0C1945EC;     // word +0
constexpr uint32_t kKind5Distances = 0x0C1946F8;     // word +4; the same table holds the fixed level steps
constexpr uint32_t kKind10Distances = 0x0C1947EC;    // word +0
constexpr uint32_t kKind11Distances = 0x0C194954;    // word +0
constexpr uint32_t kLevelStepA = kKind5Distances + 252;      // float: kind 10, level 2 and up from the first band
constexpr uint32_t kLevelStepB = kKind5Distances + 352 + 4;  // float: kind 10, level 3 and up
constexpr uint32_t kLevelStepC = kKind5Distances + 240 + 4;  // float: kind 11, level 2 and up
// The target's tables (word +4 of each row).
constexpr uint32_t kKind6Distances = 0x0C194A48;
constexpr uint32_t kKind42Distances = 0x0C194AC0;
constexpr uint32_t kRowSize = 8;

// The AI record handed in and the players.
constexpr uint32_t kAiPlayer = 0;             // word: the player record
constexpr uint32_t kAiAction = 628;           // word: the current action record
constexpr uint32_t kAiRateRecord = 600;       // the AI's rate block; its float +4 scales the acting loops
constexpr uint32_t kAiTargetRate = 616;       // float of the target's AI record: scales his frames
constexpr uint32_t kPlayerHeading = 44;       // word: 16-bit heading
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerFrame = 1184;       // float: animation frame
constexpr uint32_t kPlayerFrameRate = 1192;   // float: frames per step
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kActionKind = 0;           // word of an action record
constexpr uint32_t kActionType = 17;          // u8 of an action record

// The animation records (the context's object array, by index).
constexpr uint32_t kCtxObjects = 56;
constexpr uint32_t kAnimation4 = 4, kAnimation5 = 5, kAnimation6 = 6, kAnimation42 = 42;
constexpr uint32_t kAnimationLevelStep = 36;  // float: distance per level (acting) or per loop (target)
constexpr uint32_t kAnimationLength = 88;     // float
constexpr uint32_t kAnimationLoopStart = 92, kAnimationKeyFrame = 96;  // floats

constexpr uint8_t kTypeActing = 2, kTypeTarget6 = 6, kTypeTarget42 = 10;
constexpr uint32_t kKindActing4 = 4, kKindActing5 = 5, kKindActing10 = 10, kKindActing11 = 11;
constexpr uint32_t kKindTarget6 = 6, kKindTarget42 = 42;
constexpr int32_t kTarget6LastFrame = 14, kTarget42LastFrame = 29;

uint32_t animation(ContextPointer context, uint32_t index) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxObjects) + 4 * index);
}

// The game's round-up of a frame count: the truncation when the value is whole, else the truncation of value + 1.
int32_t round_up(float value) {
    const float whole = static_cast<float>(static_cast<int32_t>(op_ftrc(value)));
    return static_cast<int32_t>(op_ftrc(value - whole == 0.0f ? value : value + 1.0f));
}

float row_word(uint32_t table, int32_t row, uint32_t word) {
    return load<float>(table + kRowSize * static_cast<uint32_t>(row) + word);
}

// The acting player's timing: the distance and the moment (in steps, possibly stretched by the level).
struct ActingTiming {
    float distance;
    float moment;
};

class ActingPlayer {
public:
    ActingPlayer(uint32_t ai, uint32_t player, int32_t level) : ai_(ai), player_(player), level_(level) {}

    float frame() const { return load<float>(player_ + kPlayerFrame); }

    // The steps to the key frame `key`, rounded up.
    float steps_to(float key) const {
        return static_cast<float>(round_up((-frame() + key) / load<float>(player_ + kPlayerFrameRate)));
    }

    // The level `levelBase` and up adds the animation's per-level distance to `distance` and its loops to the
    // moment.
    ActingTiming with_levels(uint32_t record, float distance, int32_t levelBase, float key) const {
        const float levels = static_cast<float>(level_ - levelBase);
        distance = distance + load<float>(record + kAnimationLevelStep) * levels / 2.0f;
        const float steps = steps_to(key);
        const float half = levels / 2.0f;
        const float loop = (load<float>(record + kAnimationKeyFrame) - load<float>(record + kAnimationLoopStart)) /
                           (load<float>(record + kAnimationLength) * load<float>(ai_ + kAiRateRecord + 4));
        return {distance, half * loop + steps};
    }

    int32_t level() const { return level_; }

private:
    uint32_t ai_, player_;
    int32_t level_;
};

// Kinds 4 and 5: a key frame by the frame's band, the levels from 1.
ActingTiming time_banded(const ActingPlayer& acting, uint32_t record, uint32_t table, uint32_t word, float band,
                         float lateKey) {
    const int32_t row = round_up(acting.frame());
    const float distance = row_word(table, row, word);
    const float key = acting.frame() > band ? lateKey : band;
    return acting.with_levels(record, distance, 1, key);
}

// Kind 10: three bands of the frame (to 17, to 31, beyond) with key frames 17, 31 and 44; the first levels take
// fixed steps, the rest the animation's levels.
ActingTiming time_kind10(const ActingPlayer& acting, uint32_t record) {
    constexpr float kKeyFirst = 17.0f, kKeySecond = 31.0f, kKeyLast = 44.0f;
    float distance = row_word(kKind10Distances, round_up(acting.frame()), 0);
    const int32_t level = acting.level();
    if (!(acting.frame() > kKeyFirst)) {
        if (level == 1) return {distance, acting.steps_to(kKeyFirst)};
        if (level == 2) return {distance + load<float>(kLevelStepA), acting.steps_to(kKeySecond)};
        distance = distance + load<float>(kLevelStepB);
        distance = distance + load<float>(kLevelStepA);
        if (level == 3) return {distance, acting.steps_to(kKeyLast)};
        return acting.with_levels(record, distance, 3, kKeyLast);
    }
    if (!(acting.frame() > kKeySecond)) {
        if (level == 1) return {distance, acting.steps_to(kKeySecond)};
        distance = distance + load<float>(kLevelStepB);
        if (level == 2) return {distance, acting.steps_to(kKeyLast)};
        return acting.with_levels(record, distance, 2, kKeyLast);
    }
    return acting.with_levels(record, distance, 1, kKeyLast);
}

// Kind 11: two bands (to 15, beyond) with key frames 15 and 30.
ActingTiming time_kind11(const ActingPlayer& acting, uint32_t record) {
    constexpr float kKeyFirst = 15.0f, kKeyLast = 30.0f;
    float distance = row_word(kKind11Distances, round_up(acting.frame()), 0);
    const int32_t level = acting.level();
    if (!(acting.frame() > kKeyFirst)) {
        if (level == 1) return {distance, acting.steps_to(kKeyFirst)};
        distance = distance + load<float>(kLevelStepC);
        if (level == 2) return {distance, acting.steps_to(kKeyLast)};
        return acting.with_levels(record, distance, 2, kKeyLast);
    }
    return acting.with_levels(record, distance, 1, kKeyLast);
}

// The target's distance at the acting player's moment, or false when his frame falls outside the table.
bool target_distance(uint32_t target, uint32_t record, uint32_t table, int32_t lastFrame, float moment,
                     float& distance) {
    const uint32_t ai = load<uint32_t>(target + kPlayerAi);
    const float frame = load<float>(target + kPlayerFrame);
    distance = row_word(table, round_up(frame), 4);
    const float scale = load<float>(record + kAnimationLength) * load<float>(ai + kAiTargetRate);
    float ahead = moment - (load<float>(record + kAnimationKeyFrame) - frame) / scale;
    if (0.0f > ahead) {
        // Before his key frame: the distance at the frame he will have reached is taken off.
        const float reached = moment * (load<float>(record + kAnimationLength) * load<float>(ai + kAiTargetRate)) +
                              load<float>(target + kPlayerFrame);
        const int32_t row = round_up(reached);
        if (row < 0 || row > lastFrame) return false;
        distance = distance - row_word(table, row, 4);
        return true;
    }
    // After it: whole loops add the per-loop distance, the rest is looked up.
    const float loop = (load<float>(record + kAnimationKeyFrame) - load<float>(record + kAnimationLoopStart)) /
                       (load<float>(record + kAnimationLength) * load<float>(ai + kAiTargetRate));
    while (ahead > loop) {
        ahead = ahead - loop;
        distance = distance + load<float>(record + kAnimationLevelStep);
    }
    ahead = ahead * load<float>(record + kAnimationLength);
    const int32_t row = round_up(ahead * load<float>(ai + kAiTargetRate));
    if (row < 0 || row > lastFrame) return false;
    distance = distance + row_word(table, row, 4);
    return true;
}

// The player's position moved by `distance` along his heading, stored at `out` (x, z).
void store_projected(uint32_t player, float distance, uint32_t out) {
    const math::SineCosine heading = math::fsca_sin_cos(load<uint16_t>(player + kPlayerHeading));
    const float dx = heading.sin * distance, dz = heading.cos * distance;
    store<float>(out, load<float>(player + kPlayerX) + dx);
    store<float>(out + 4, load<float>(player + kPlayerZ) + dz);
}

}  // namespace

int32_t project_action_points(uint32_t ai, uint32_t target, uint32_t level, uint32_t actingOut,
                              ContextPointer context) {
    const uint32_t targetOut = stack_argument<uint32_t>(0);  // the fifth argument: the target's point
    const int32_t levelIndex = static_cast<uint8_t>(level);
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    const uint32_t action = load<uint32_t>(ai + kAiAction);
    const uint32_t targetAction = load<uint32_t>(load<uint32_t>(target + kPlayerAi) + kAiAction);
    if (levelIndex < 1 || load<uint8_t>(action + kActionType) != kTypeActing) return 0;
    if (load<uint32_t>(targetAction + kActionKind) != kKindTarget6 &&
        load<uint32_t>(targetAction + kActionKind) != kKindTarget42)
        return 0;

    const ActingPlayer acting(ai, player, levelIndex);
    ActingTiming timing;
    switch (load<uint32_t>(action + kActionKind)) {
        case kKindActing4:
            timing = time_banded(acting, animation(context, kAnimation4), kKind4Distances, 0, 17.0f, 33.0f);
            break;
        case kKindActing5:
            timing = time_banded(acting, animation(context, kAnimation5), kKind5Distances, 4, 15.0f, 29.0f);
            break;
        case kKindActing10: timing = time_kind10(acting, animation(context, kAnimation5)); break;
        case kKindActing11: timing = time_kind11(acting, animation(context, kAnimation4)); break;
        default: return 0;
    }

    float targetDistance;
    const uint8_t targetType = load<uint8_t>(targetAction + kActionType);
    if (targetType == kTypeTarget6) {
        if (load<uint32_t>(targetAction + kActionKind) != kKindTarget6) return 0;
        if (!target_distance(target, animation(context, kAnimation6), kKind6Distances, kTarget6LastFrame, timing.moment,
                             targetDistance))
            return 0;
    } else if (targetType == kTypeTarget42) {
        if (load<uint32_t>(targetAction + kActionKind) != kKindTarget42) return 0;
        if (!target_distance(target, animation(context, kAnimation42), kKind42Distances, kTarget42LastFrame,
                             timing.moment, targetDistance))
            return 0;
    } else {
        return 0;
    }

    store_projected(player, timing.distance, actingOut);
    store_projected(target, targetDistance, targetOut);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E2988, ai_project_action_points, game::player::project_action_points)
