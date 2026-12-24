// Intercept tests of the AI: where the ball's track will be when a player could reach it, and whether that point is
// usable. The track is looked up with match_track_lookup (match_track_sample_at) a whole number of steps ahead; the point
// is then judged by ai_intercept_point_judge (ai_evaluate_vector_target), filtered by its height, and written into the caller's
// candidate record (+0x1C..+0x24 the point, +40/+44 its offset from the player's reach point). The context (r14)
// is the match context.
#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "match/functions.h"
#include "math/fsca.h"
#include "math/functions.h"
#include "player/ai/functions.h"
#include "player/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairTolerance = 0x0C192958;  // float per pair number

constexpr uint32_t kContextWorld = 4;  // word: world record; s8 at +0 is its mode (2: no intercepts)
constexpr uint32_t kContextObjects = 56;  // object record per object id
constexpr uint32_t kWorldOwnerSide = 14504;  // word: side that owns the ball
constexpr uint32_t kWorldLastTouch = 14496;  // word: copied into the AI record on success

constexpr uint32_t kPlayerSide = 12;  // s8
constexpr uint32_t kPlayerFlag13 = 13;  // s8: zero lets kinds 77..79 use the plain height limit
constexpr uint32_t kPlayerReachIndex = 17;  // s8: index of the object's reach point
constexpr uint32_t kPlayerHeading = 44;  // word: binary angle
constexpr uint32_t kPlayerObjectId = 68;  // s16
constexpr uint32_t kPlayerWindow = 1184;  // float: time already used
constexpr uint32_t kPlayerAi = 3328;  // word: AI record
constexpr uint32_t kAiBusy = 741;  // s8 of the AI record: non-zero skips the height filter
constexpr uint32_t kAiLastTouch = 736;  // word of the AI record

constexpr uint32_t kObjectKind = 17;  // u8
constexpr uint32_t kObjectReachPoints = 48;  // 12-byte points (x, y, z)

constexpr int8_t kWorldModeNoIntercept = 2;
constexpr uint8_t kKindLowFirst = 77, kKindLowLast = 79;
constexpr float kLowKindHeight = 0x1.6CCCCCp+1f;  // 2.8499999 (0x40366666)

uint32_t object_record(uint32_t ctx, uint32_t player) {
    const int32_t id = load<int16_t>(player + kPlayerObjectId);
    return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * static_cast<uint32_t>(id));
}

uint32_t reach_point(uint32_t object, uint32_t player) {
    const int32_t index = load<int8_t>(player + kPlayerReachIndex);
    return object + kObjectReachPoints + 12 * static_cast<uint32_t>(index);
}

}  // namespace

// ai_intercept_test @0C065874: the track point `steps` = ceil((time - window) / rate) ahead must exist and pass
// ai_intercept_point_judge, whose result is returned (1 = usable). A usable point is dropped (0) when the AI record is idle and
// the point is too high: for kinds 77..79 of a player with +13 clear above 2.85, otherwise when the height above
// the reach point squared exceeds the pair tolerance squared, doubled twice against a side not owning the ball.
// With a track the candidate gets the point and its offset from the reach point turned by the player's heading.
int32_t ai_intercept_test(uint32_t player, float time, uint32_t pair, InterceptCandidate& candidate, float rate,
                          ContextPointer context) {
    const uint32_t ctx = context.address;
    const int32_t steps = call::ratio_round_up(time - load<float>(player + kPlayerWindow), rate);
    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    if (load<int8_t>(world) == kWorldModeNoIntercept) return 0;
    float trackX = 0.0f, trackY = 0.0f, trackZ = 0.0f;
    if (call::match_track_sample_at(world, steps, trackX, trackY, trackZ) == 0) return 0;

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t object = object_record(ctx, player);
    PointXZ point{trackX, trackZ};
    int32_t result =
        call::ai_intercept_point_judge(player, pair, point, candidate, time, rate);

    if (result == 1 && load<int8_t>(ai + kAiBusy) == 0) {
        const float height = trackY;
        bool lowKind = false;
        if (load<int8_t>(player + kPlayerFlag13) == 0 && load<uint8_t>(object + kObjectKind) >= kKindLowFirst) {
            lowKind = !(load<uint8_t>(object + kObjectKind) > kKindLowLast);
        }
        if (lowKind) {
            if (height > kLowKindHeight) result = 0;
        } else {
            const uint32_t reach = reach_point(object, player);
            const uint32_t worldRecord = load<uint32_t>(ctx + kContextWorld);
            const float above = height - load<float>(reach + 4);
            const float tolerance = load<float>(kPairTolerance + 4 * pair);
            const bool ownerSide = load<int32_t>(worldRecord + kWorldOwnerSide) == load<int8_t>(player + kPlayerSide);
            const float factor = ownerSide ? 1.0f : 2.0f;
            const float limit = ((tolerance * factor) * tolerance) * factor;
            if (above * above > limit) result = 0;
        }
        if (result == 1) {
            store<uint32_t>(ai + kAiLastTouch, load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldLastTouch));
        }
    }

    candidate.x = trackX;
    candidate.y = trackY;
    candidate.z = trackZ;
    const uint32_t reach = reach_point(object_record(ctx, player), player);
    PointXZ turned{load<float>(reach), load<float>(reach + 8)};
    call::vec_rotate2_angle(turned, turned, load<uint32_t>(player + kPlayerHeading));
    candidate.offset = {trackX - turned.x, trackZ - turned.z};
    return result;
}

namespace {

constexpr uint32_t kContextScratch = 296;  // word: scratch record the anchors are written to (+1136, +1144)
constexpr uint32_t kScratchX = 1136, kScratchZ = 1144;

constexpr uint32_t kAiPointX = 524, kAiPointZ = 528;  // floats of the AI record: the AI's own point
constexpr uint32_t kAiMode = 208;  // u8: mode 2 aims the candidate when the point is not usable
constexpr uint32_t kAiPointTouch = 552;  // word copied into +736 before the test

constexpr uint32_t kObjectReach = 28;  // float of the object record

constexpr uint8_t kAiModeAim = 2;
constexpr float kMinusZero = -0.0f;

}  // namespace

// ai_point_target_test @0C065A38: tests the AI record's own point (+524, +528) as an intercept target with ai_intercept_point_judge (pair
// 0), the point taken relative to the gap between the player's two anchor points. A usable point becomes the
// candidate's point and offset (result 1). Otherwise, in AI mode 2, the candidate gets the direction from anchor 0
// to the AI point, scaled by the object's reach, and its angle (result 0).
int32_t ai_point_target_test(uint32_t player, InterceptCandidate& candidate, float time, float rate, ContextPointer context) {
    const uint32_t ctx = context.address;
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t scratch = load<uint32_t>(ctx + kContextScratch);

    call::ai_place_at_player_anchor(player, 0);
    const PointXZ anchor0{load<float>(scratch + kScratchX), load<float>(scratch + kScratchZ)};
    call::ai_place_at_player_anchor(player, 1);
    const PointXZ anchor1{load<float>(scratch + kScratchX), load<float>(scratch + kScratchZ)};
    const float gapX = anchor0.x - anchor1.x, gapZ = anchor0.z - anchor1.z;
    const float aiX = load<float>(ai + kAiPointX), aiZ = load<float>(ai + kAiPointZ);
    PointXZ point{aiX - gapX, aiZ - gapZ};
    store<uint32_t>(ai + kAiLastTouch, load<uint32_t>(ai + kAiPointTouch));

    if (call::ai_intercept_point_judge(player, 0, point, candidate, time, rate) != 0) {
        candidate.x = aiX;
        candidate.y = 0.0f;
        candidate.z = aiZ;
        candidate.offset = {aiX, aiZ};
        return 1;
    }
    if (load<uint8_t>(ai + kAiMode) != kAiModeAim) return 0;

    const float reach = load<float>(object_record(ctx, player) + kObjectReach);
    const uint32_t heading =
        static_cast<uint16_t>(call::math_atan2_fixed(aiX - anchor0.x + kMinusZero, aiZ - anchor0.z + kMinusZero));
    const math::SineCosine unit = math::fsca_sin_cos(heading);
    candidate.velocity = {unit.sin * reach, unit.cos * reach};
    candidate.speed = reach;
    candidate.heading = heading;
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C065874, ai_intercept_test, game::player::ai_intercept_test)
VS2_GAME_FUNCTION(0x0C065A38, ai_point_target_test, game::player::ai_point_target_test)
