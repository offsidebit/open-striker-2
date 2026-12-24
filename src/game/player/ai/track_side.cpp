// A side test of the AI (called from 0C05EEA2): from the record's reference point (+252 x, +260 z), do the ball and
// the track point a few steps ahead lie on different sides of a heading? First the record's heading (+52) turned by
// its descriptor's turn (+84, negated when +221 is set) is used; when both lie on the same side, the reversed
// directions are compared against the ball's own heading instead. Each direction is a stack vector (dx, dz, -1)
// whose angle the original takes only while the third component is negative - always - and otherwise uses the word
// after the vector, so the rewrite does the same. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "match/functions.h"
#include "math/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;            // word: world record, the ball record at +14488
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallHeading = 6;             // s16
constexpr uint32_t kBallX = 8, kBallZ = 16;

constexpr uint32_t kRecordDescriptor = 4;        // word: descriptor (u8 +24 mode, word +84 a turn)
constexpr uint32_t kRecordHeading = 52;          // word
constexpr uint32_t kRecordTrackStep = 224;       // word: track position; the point 5 steps on is used
constexpr uint32_t kRecordX = 252, kRecordZ = 260;   // floats: the reference point
constexpr uint32_t kRecordMirror = 221;          // s8: non-zero negates the descriptor's turn
constexpr uint32_t kRecordMode = 208;            // u8: 1 enables the test
constexpr uint32_t kDescriptorMode = 24;         // u8: 2 enables the test
constexpr uint32_t kDescriptorTurn = 84;         // word
constexpr uint32_t kStepsAhead = 5;
constexpr float kMinusZero = -0.0f;

int32_t sign_of(int32_t value) { return value >= 0 ? 1 : -1; }

}  // namespace

// ai_track_side_test @0C063210: 1 when the two directions fall on different sides, else 0 (also when the test is not
// enabled or the track point is missing).
int32_t ai_track_side_test(uint32_t record, ContextPointer context) {
    const uint32_t ctx = context.address;
    if (load<uint8_t>(record + kRecordMode) != 1) return 0;
    if (load<uint8_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorMode) != 2) return 0;
    const PointXZ reference{load<float>(record + kRecordX), load<float>(record + kRecordZ)};
    PointXZ track;
    const uint32_t steps = load<uint32_t>(record + kRecordTrackStep) + kStepsAhead;
    if (call::match_track_point(load<uint32_t>(ctx + kContextWorld), steps, track) != 1) return 0;

    const uint32_t baseHeading = load<uint32_t>(record + kRecordHeading);
    uint32_t turn = load<uint32_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorTurn);
    if (load<int8_t>(record + kRecordMirror) != 0) turn = 0 - turn;
    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const PointXZ toBall{load<float>(ball + kBallX) - reference.x, load<float>(ball + kBallZ) - reference.z};
    const PointXZ toTrack{track.x - reference.x, track.z - reference.z};
    const uint32_t heading = (baseHeading + turn) & 0xFFFF;

    const auto angle_of = [&](float x, float z) -> uint32_t {
        return static_cast<uint16_t>(static_cast<int16_t>(call::math_atan2_fixed(x + kMinusZero, z + kMinusZero)));
    };
    const int32_t ballDifference = static_cast<int16_t>(angle_of(toBall.x, toBall.z) - heading);
    const int32_t trackDifference = static_cast<int16_t>(angle_of(toTrack.x, toTrack.z) - heading);
    if (sign_of(ballDifference) != sign_of(trackDifference)) return 1;

    const auto ball_heading = [&]() {
        return static_cast<uint32_t>(static_cast<int32_t>(
            load<int16_t>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallHeading)));
    };
    const int32_t backBallDifference = static_cast<int16_t>(angle_of(-toBall.x, -toBall.z) - ball_heading());
    const int32_t backTrackDifference = static_cast<int16_t>(angle_of(-toTrack.x, -toTrack.z) - ball_heading());
    return sign_of(backBallDifference) == sign_of(backTrackDifference) ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C063210, ai_track_side_test, game::player::ai_track_side_test)
