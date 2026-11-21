// The judgement of an intercept point (ai_intercept_test and ai_point_target_test): can the player reach the
// track point in time from where it stands after advancing its animation by the given time?
//
// The player's pose is advanced (all of it, or the pose groups of a pair row), its reference point taken (the
// context's point record, or the midpoint of the pair row's two slots), and the candidate record is filled with the
// step count, the speed needed and its direction. The point is judged reachable when that speed does not exceed
// the player's object speed (+28) scaled by a situation factor.
#include <cmath>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kProbeAdvance = 0x0C0DA91A;        // player_probe_advance(player, time)
constexpr uint32_t kProbeAdvanceMasked = 0x0C0DA97A;  // player_probe_advance_masked(player, mask, time)
constexpr uint32_t kPairMidpoint = 0x0C07BD98;        // ai_pair_midpoint(record, pair, &x, &z)
constexpr uint32_t kRatioRoundUp = 0x0C109E6A;        // ratio_round_up(a, b): a / b in whole units, rounded up
constexpr uint32_t kNearTrackPoint = 0x0C0A3A10;      // ai_near_track_point(controller) -> non-zero when near
constexpr uint32_t kPairMasks = 0x0C192A68;           // word per pair row: the pose groups it advances

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextObjects = 56;     // object record per object id
constexpr uint32_t kContextControllers = 84; // word per side
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kContextPoint = 296;      // word: record whose position (+1136, +1144) is the plain reference
constexpr uint32_t kWorldClock = 4;          // word
constexpr uint32_t kWorldPhase = 15496;      // word: record whose u8 +16 is the play phase
constexpr uint32_t kPhaseCode = 16;
constexpr uint32_t kMatchSideA = 60;         // word: player index, -2 none
constexpr int32_t kNone = -2;
constexpr uint32_t kControllerTrack = 56;    // word: zero without a track

constexpr uint32_t kPlayerFlag13 = 13;       // s8
constexpr uint32_t kPlayerSide = 14;         // s8
constexpr uint32_t kPlayerObjectId = 68;     // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerWindow = 1184;     // float: time already used
constexpr uint32_t kPlayerAi = 3328;         // word: AI record
constexpr uint32_t kAiFlag763 = 763;         // s8

constexpr uint32_t kObjectId = 0;            // word
constexpr uint32_t kObjectCode = 16;         // u8
constexpr uint32_t kObjectKind = 17;         // u8
constexpr uint32_t kObjectSpeed = 28;        // float
constexpr uint32_t kFastObjectId = 397;

// The candidate record.
constexpr uint32_t kCandidateSteps = 0;      // word
constexpr uint32_t kCandidateFarther = 4;    // u8: 1 when the player is farther from the reference than the point
constexpr uint32_t kCandidateVelocity = 8;   // x, z: the needed speed along the heading
constexpr uint32_t kCandidateSpeed = 16;     // float
constexpr uint32_t kCandidateHeading = 20;   // word: u16 binary angle

constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

// The situation factor applied to the object's speed: 0 makes every point unreachable.
float speed_factor(uint32_t player, uint32_t object, uint32_t ctx) {
    float factor = 0.5f;
    if (load<uint32_t>(object + kObjectId) == kFastObjectId) factor = 2.0f;
    if (load<int8_t>(player + kPlayerFlag13) == 0 && load<uint8_t>(object + kObjectKind) >= 71) {
        const uint32_t controller =
            load<uint32_t>(ctx + kContextControllers + 4 * signed_index(load<int8_t>(player + kPlayerSide)));
        if (load<uint32_t>(controller + kControllerTrack) == 0) return 0.0f;
        return call_game<int32_t>(kNearTrackPoint, controller) != 0 ? factor : 0.0f;
    }
    if (load<uint8_t>(object + kObjectKind) == 15) {
        factor = 0.25f;
        if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSideA) == kNone) return factor;
        const uint32_t index = load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSideA);
        const uint32_t other = load<uint32_t>(ctx + kContextPlayers + 4 * index);
        if (load<int8_t>(other + kPlayerSide) == load<int8_t>(player + kPlayerSide)) return factor;
        return load<int8_t>(load<uint32_t>(other + kPlayerAi) + kAiFlag763) == 1 ? 0.0f : factor;
    }
    if (load<uint8_t>(object + kObjectCode) != 4) return factor;
    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    const uint32_t phase = load<uint8_t>(load<uint32_t>(world + kWorldPhase) + kPhaseCode);
    if (phase != 7 && phase != 3) return factor;
    return load<int32_t>(world + kWorldClock) > 6 ? factor : 0.0f;
}

}  // namespace

// ai_intercept_point_judge(player, pair, point, candidate, time, rate): 1 when the track point (x +0, z +4) is
// reachable. `pair` 0 measures from the context's reference point, otherwise from the pair row's midpoint.
int32_t intercept_point_judge(uint32_t player, uint32_t pair, uint32_t point, uint32_t candidate, float time,
                              float rate, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Five saved registers, fr12..fr15, the return address and 20 bytes of locals: the reference point (z +0,
    // x +4), the heading word (+8), `rate` (+12) and the s16 heading (+16).
    GuestFrame frame(60);
    constexpr uint32_t kRefZ = 0, kRefX = 4, kHeadingWord = 8, kRate = 12, kHeading = 16;
    store<float>(frame[kRate], rate);
    const uint32_t reference = load<uint32_t>(ctx + kContextPoint);
    if (pair == 0) {
        call_game(kProbeAdvance, player, time);
        store<float>(frame[kRefX], load<float>(reference + kPlayerX));
        store<float>(frame[kRefZ], load<float>(reference + kPlayerZ));
    } else {
        call_game(kProbeAdvanceMasked, player, load<uint32_t>(kPairMasks + 4 * pair), time);
        call_game(kPairMidpoint, reference, pair, frame[kRefX], frame[kRefZ]);
    }

    {
        const float dz = load<float>(point + 4) - load<float>(frame[kRefZ]);
        const float dx = load<float>(point) - load<float>(frame[kRefX]);
        store<int16_t>(frame[kHeading], static_cast<int16_t>(context_angle(ctx, dx, dz)));
    }
    using gfx::vector_unit::planar_length_squared;
    const float toReference = planar_length_squared(load<float>(player + kPlayerX) - load<float>(frame[kRefX]),
                                                    load<float>(player + kPlayerZ) - load<float>(frame[kRefZ]));
    const float toPoint = planar_length_squared(load<float>(player + kPlayerX) - load<float>(point),
                                                load<float>(player + kPlayerZ) - load<float>(point + 4));
    const float steps = static_cast<float>(call_game<int32_t>(
        kRatioRoundUp, time - load<float>(player + kPlayerWindow), load<float>(frame[kRate])));

    // The speed needed to cover the reference-to-point distance in that many steps (computed twice, as the
    // original does when the distance is not negligible).
    float speed;
    if (steps > 0.0f) {
        const auto distance_square = [&] {
            const float dx = load<float>(frame[kRefX]) - load<float>(point);
            const float dz = load<float>(frame[kRefZ]) - load<float>(point + 4);
            const float dzSquare = dz * dz;
            return dx * dx + dzSquare;
        };
        const float distance = kTinySquare > distance_square() ? 0.0f : std::sqrt(distance_square());
        speed = distance / steps;
    } else {
        speed = 0.0f;
    }

    store<uint8_t>(candidate + kCandidateFarther, toReference > toPoint ? 1 : 0);
    const uint32_t heading = load<uint16_t>(frame[kHeading]);
    store<uint32_t>(frame[kHeadingWord], heading);
    const math::SineCosine direction = math::fsca_sin_cos(heading);
    const uint32_t wholeSteps = op_ftrc(steps);
    g_cpu.fpul = wholeSteps;
    store<float>(candidate + kCandidateVelocity, direction.sin);
    store<float>(candidate + kCandidateVelocity + 4, direction.cos);
    store<float>(candidate + kCandidateVelocity, load<float>(candidate + kCandidateVelocity) * speed);
    store<float>(candidate + kCandidateVelocity + 4, load<float>(candidate + kCandidateVelocity + 4) * speed);
    store<float>(candidate + kCandidateSpeed, speed);
    store<uint32_t>(candidate + kCandidateHeading, load<uint32_t>(frame[kHeadingWord]));
    store<uint32_t>(candidate + kCandidateSteps, wholeSteps);

    const uint32_t objectSlot = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerObjectId)));
    const uint32_t object = load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * objectSlot);
    const float factor = speed_factor(player, object, ctx);
    return speed > load<float>(object + kObjectSpeed) * factor ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C065C02, ai_intercept_point_judge, game::player::intercept_point_judge)
