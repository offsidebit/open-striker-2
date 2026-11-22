// Target-point selection for a player's AI record: the routine that decides whether the requested point is used as it
// is or first refined by one of the three point adjusters.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/ai/records.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

using layout::kSetTargetPos;
using layout::PlayerRecord;

// The three point adjusters: (ai, &x, &z) with the requested point in (x, z) as float arguments; each writes the
// refined point through the two pointers.
constexpr uint32_t kAdjustNear = 0x0C0C8DCC;   // kinds 1 and 2
constexpr uint32_t kAdjustClamp = 0x0C0C8C68;  // kind 3
constexpr uint32_t kAdjustAngle = 0x0C0C8930;  // any other kind

// World record (MatchContext::world) word at +0x3898: the ball record, whose floats +8 / +0x10 are its x / z; the
// float at +0x14 is compared with a 1.1 floor before a point is refined.
constexpr uint32_t kWorldBall = 0x3898;
constexpr uint32_t kBallX = 0x08, kBallZ = 0x10, kBallField14 = 0x14;

uint32_t ball_record(const MatchContext& ctx) { return load<uint32_t>(ctx.world() + kWorldBall); }

// Distance as the game computes it: below the epsilon the square root is skipped and the distance is 0.
float planar_distance(float dx, float dz) {
    const float kEpsilon = float_from_bits(0x33D6BF94);  // 1e-7, one ulp below 1e-7f
    const float dz2 = dz * dz;
    const float sumSquares = dx * dx + dz2;
    return kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
}

}  // namespace

// Sets the AI record's target to (x, z) with the given mode and value (0C0C87A4). A record with a forced point
// (+0xEC == 1) gets that point instead. Otherwise the point is refined by an adjuster, chosen by `kind`, only when
// the player is at least the reach (4.2 for kind 1 or a sub-record state 4, else 3.6) away from it, the ball field
// +0x14 is at least 1.1 and the point is at least 0.4 away from the ball. Returns the target setter's result.
void ai_set_target_point_refined(uint32_t ai, uint32_t mode, uint32_t value, uint32_t kindArgument, float x, float z,
                     ContextPointer context) {
    constexpr uint32_t kAiSubRecord = 0x274;      // word: sub-record whose byte +0x12 is a state
    constexpr uint32_t kSubRecordState = 0x12;
    constexpr uint8_t kStateFar = 4;
    constexpr uint32_t kAiForced = 0xEC;          // u8: 1 = use the forced point
    constexpr uint32_t kAiForcedX = 0x37C, kAiForcedZ = 0x380;
    constexpr int8_t kKindFar = 1;
    const float kReachFar = 0x1.0CCCCCp+2f;      // 4.2 (0x40866666)
    const float kReachNear = 0x1.CCCCCCp+1f;     // 3.6 (0x40666666)
    const float kMinBallField14 = float_from_bits(0x3F8CCCCC);  // 1.1, one ulp below 1.1f
    const float kMinBallDistance = float_from_bits(0x3ECCCCCC);  // 0.4, one ulp below 0.4f
    constexpr uint32_t kSavedBytes = 20;          // three registers, fr12 and the return address
    constexpr uint32_t kLocalBytes = 8;           // the refined point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;

    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const int8_t kind = static_cast<int8_t>(kindArgument);
    const PlayerRecord self(load<uint32_t>(ai));
    const float reach =
        kind == kKindFar || load<uint8_t>(load<uint32_t>(ai + kAiSubRecord) + kSubRecordState) == kStateFar
            ? kReachFar
            : kReachNear;

    if (load<uint8_t>(ai + kAiForced) == 1) {
        return call_game<void>(kSetTargetPos, ai, mode, value, load<float>(ai + kAiForcedX),
                                  load<float>(ai + kAiForcedZ));
    }
    const bool refine = !(reach > planar_distance(self.x() - x, self.z() - z)) &&
                        !(kMinBallField14 > load<float>(ball_record(ctx) + kBallField14)) &&
                        !(kMinBallDistance > planar_distance(x - load<float>(ball_record(ctx) + kBallX),
                                                             z - load<float>(ball_record(ctx) + kBallZ)));
    if (!refine) return call_game<void>(kSetTargetPos, ai, mode, value, x, z);

    const uint32_t adjuster = kind == 1 || kind == 2 ? kAdjustNear : kind == 3 ? kAdjustClamp : kAdjustAngle;
    call_game<void>(adjuster, ai, frame[kLocalX], frame[kLocalZ], x, z);
    // The result in r0 is whatever the setter leaves there (incidental; it is passed through, never tested).
    return call_game<void>(kSetTargetPos, ai, mode, value, load<float>(frame[kLocalX]),
                              load<float>(frame[kLocalZ]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C87A4, ai_set_target_point_refined, game::player::ai_set_target_point_refined)
