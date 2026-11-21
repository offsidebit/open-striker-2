// A side test of the AI (called from 0C05EEA2): from the record's reference point (+252 x, +260 z), do the ball and
// the track point a few steps ahead lie on different sides of a heading? First the record's heading (+52) turned by
// its descriptor's turn (+84, negated when +221 is set) is used; when both lie on the same side, the reversed
// directions are compared against the ball's own heading instead. Each direction is a stack vector (dx, dz, -1)
// whose angle the original takes only while the third component is negative - always - and otherwise uses the word
// after the vector, so the rewrite does the same. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTrackPoint = 0x0C071E08;     // match_track_point(world, steps, &point) -> 1 when found

constexpr uint32_t kContextAngle = 0;            // word: the angle function, (dx, dz) -> binary angle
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

// sub_0c063210 @0C063210: 1 when the two directions fall on different sides, else 0 (also when the test is not
// enabled or the track point is missing).
int32_t ai_track_side_test(uint32_t record, ContextPointer context) {
    const uint32_t ctx = context.address;
    // r13, the return address and 88 bytes of locals: four direction vectors (+8, +24, +40, +56), the reference
    // point (+72), the track point (+80), the world (+4) and the first difference (+0).
    GuestFrame frame(96);
    const uint32_t difference = frame[0], worldSlot = frame[4];
    const uint32_t backToTrack = frame[8], backToBall = frame[24], toTrack = frame[40], toBall = frame[56];
    const uint32_t reference = frame[72], track = frame[80];

    if (load<uint8_t>(record + kRecordMode) != 1) return 0;
    if (load<uint8_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorMode) != 2) return 0;
    const float refZ = load<float>(record + kRecordZ);
    store<float>(reference, load<float>(record + kRecordX));
    store<float>(reference + 4, refZ);
    const uint32_t steps = load<uint32_t>(record + kRecordTrackStep) + kStepsAhead;
    if (call_game<int32_t>(kTrackPoint, load<uint32_t>(ctx + kContextWorld), steps, track) != 1) return 0;

    const uint32_t baseHeading = load<uint32_t>(record + kRecordHeading);
    uint32_t turn = load<uint32_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorTurn);
    if (load<int8_t>(record + kRecordMirror) != 0) turn = 0 - turn;
    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    store<uint32_t>(worldSlot, world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float ballDz = load<float>(ball + kBallZ) - load<float>(reference + 4);
    const float ballDx = load<float>(ball + kBallX) - load<float>(reference);
    store<float>(toBall, ballDx);
    store<float>(toBall + 4, ballDz);
    store<float>(toBall + 8, -1.0f);
    store<float>(toTrack, load<float>(track) - load<float>(reference));
    store<float>(toTrack + 4, load<float>(track + 4) - load<float>(reference + 4));
    store<float>(toTrack + 8, -1.0f);
    const uint32_t heading = (baseHeading + turn) & 0xFFFF;

    const auto angle_of = [&](uint32_t vector) -> uint32_t {
        if (!(0.0f > load<float>(vector + 8))) return load<uint32_t>(vector + 12);
        const float z = load<float>(vector + 4) + kMinusZero;
        const float x = load<float>(vector) + kMinusZero;
        const int32_t angle = call_game<int32_t>(load<uint32_t>(ctx + kContextAngle), x, z);
        return static_cast<uint16_t>(static_cast<int16_t>(angle));
    };
    store<int32_t>(difference, static_cast<int16_t>(angle_of(toBall) - heading));
    const int32_t trackDifference = static_cast<int16_t>(angle_of(toTrack) - heading);
    if (sign_of(load<int32_t>(difference)) != sign_of(trackDifference)) return 1;

    store<float>(backToBall, -load<float>(toBall));
    store<float>(backToBall + 4, -load<float>(toBall + 4));
    store<float>(backToBall + 8, -1.0f);
    store<float>(backToTrack, -load<float>(toTrack));
    store<float>(backToTrack + 4, -load<float>(toTrack + 4));
    store<float>(backToTrack + 8, -1.0f);
    const auto ball_heading = [&]() {
        return static_cast<uint32_t>(static_cast<int32_t>(
            load<int16_t>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallHeading)));
    };
    const uint32_t backBallAngle = angle_of(backToBall);
    store<int32_t>(difference, static_cast<int16_t>(backBallAngle - ball_heading()));
    const uint32_t backTrackAngle = angle_of(backToTrack);
    const int32_t backTrackDifference = static_cast<int16_t>(backTrackAngle - ball_heading());
    return sign_of(load<int32_t>(difference)) == sign_of(backTrackDifference) ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C063210, ai_track_side_test, game::player::ai_track_side_test)
