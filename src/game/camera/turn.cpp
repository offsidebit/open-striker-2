// How the camera's heading turns: the rate for each state and the curve that applies it.
#include <cmath>
#include <cstdint>

#include "camera/functions.h"
#include "abi.h"
#include "camera/camera_record.h"
#include "engine/functions.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/functions.h"
#include "player/action_word.h"
#include "player/ai/functions.h"
#include "player/ai/game_float.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::camera {

using player::game_float;
namespace {

constexpr uint32_t kContextRecord = 24;           // in the context: address of a record
constexpr uint32_t kContextRecordSide = 8;        // byte in that record: 1 selects the positive fixed rate
constexpr int32_t kFixedTurnRate = 64;            // state 1: rate magnitude, sign from the side byte
constexpr uint32_t kContextTimer = 8;      // context word: the timer record; its word +60 is the owner's slot
constexpr uint32_t kTimerOwnerSlot = 60;
constexpr uint32_t kContextPlayers = 196;  // context: player records per slot
constexpr uint32_t kPlayerHeadingRecord = 3328;  // word in the owner: record whose s16 +640 is the heading
constexpr uint32_t kHeading = 640;
constexpr int32_t kHalfTurn = 32768;
constexpr int32_t kSmallTurn = 2730;       // about 15 degrees
constexpr int32_t kLargeTurn = 30038;      // about 165 degrees
constexpr int8_t kNegativeClasses = 3;
constexpr uint8_t kStateSixA = 6, kStateSixB = 8;
constexpr uint32_t kStateWordSpecial = 137, kStateWordNormal = 110;

// Fields of the match context and the records it points to.
constexpr uint32_t kContextWorld = 4;  // word: world record

constexpr uint32_t kContextState = 8;  // word: match state record
constexpr uint32_t kContextTeams = 76;  // words: team records
constexpr uint32_t kStateCode = 4;  // word in the match state record: 10 selects the team's word +4
constexpr uint32_t kStateTeamA = 88;  // word: team index of the first player
constexpr uint32_t kStateTeamB = 104;  // word: team index of the second player
constexpr uint32_t kTeamPlayer = 4;  // word in a team record: a player index (used in state 10)
constexpr uint32_t kTeamCurrent = 776;  // word in a team record: index of the team's current player
constexpr uint32_t kWorldBall = 14488;  // word in the world record: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;  // floats in the ball record

// Fields of a player record.
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

float distance_to_ball(uint32_t player, uint32_t ball) {
    constexpr float kCoincident = 0x1.ad7f28p-24f;  // game value 9.99999994e-08
    const float dx = load<float>(player + kPlayerX) - load<float>(ball + kBallX);
    const float dz = load<float>(player + kPlayerZ) - load<float>(ball + kBallZ);
    const float squared = dx * dx + dz * dz;  // fmac: dx * dx added to dz * dz
    return kCoincident > squared ? 0.0f : std::sqrt(squared);
}

constexpr float kSideLimitX = 0x1.c11eb8p+4f;  // |x| beyond which the corner rules apply (28.07)
constexpr float kCornerX = 52.5f, kCornerZ = 34.0f;
constexpr float kCornerRadiusSquared = 100.0f;
constexpr int32_t kNearLimit = -1137, kWideLimit = -2730;
constexpr uint32_t kNearMode = 7, kWideMode = 6;
constexpr uint32_t kCornerValue = 240, kBlockedValue = 60, kDefaultValue = 90, kFarValue = 120;

}  // namespace

// Chooses the turn rate from the state byte (state 2 and 3 ask their own functions; state 1 uses +/-64 by the
// context record's side byte; anything else 0) and tail-calls the turning step with it.
int32_t turn_heading(camera::CameraRecord& cam, ContextPointer context) {
    int32_t rate = 0;
    switch (cam.state) {
        case 2: rate = static_cast<int32_t>(call::camera_turn_from_owner_heading(cam)); break;
        case 3: rate = call::camera_turn_from_ball(cam); break;
        case 1: {
            const uint32_t record = load<uint32_t>(context.address + kContextRecord);
            rate = load<uint8_t>(record + kContextRecordSide) == 1 ? kFixedTurnRate : -kFixedTurnRate;
            break;
        }
        default: break;
    }
    return call::camera_turn_along_curve.tail(cam, rate);
}

// camera_turn_from_owner_heading @0C0791DC: the difference d between the owner's heading and a half turn
// gives the class (|d| below kSmallTurn: 0, from kLargeTurn: 2, else 1, plus 3 when d is negative) and the turn
// limit handed on (kSmallTurn for class 1, else 0, negated with d). Returns camera_turn_limit_near_corner's result.
uint32_t turn_from_owner_heading(camera::CameraRecord& cam, ContextPointer context) {
    const uint32_t slot = load<uint32_t>(load<uint32_t>(context.address + kContextTimer) + kTimerOwnerSlot);
    const uint32_t owner = load<uint32_t>(context.address + kContextPlayers + 4 * slot);
    const uint32_t headingRecord = load<uint32_t>(owner + kPlayerHeadingRecord);
    const int32_t difference = static_cast<int16_t>(load<int16_t>(headingRecord + kHeading) - kHalfTurn);
    const int32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    const int8_t turnState = cam.appliedTurnMode;

    int32_t limit = 0;
    if (magnitude < kSmallTurn) {
        cam.turnMode = 0;
    } else if (magnitude < kLargeTurn) {
        limit = kSmallTurn;
        cam.turnMode = 1;
    } else {
        cam.turnMode = 2;
    }
    if (difference < 0) {
        limit = -limit;
        cam.turnMode = static_cast<int8_t>(cam.turnMode + kNegativeClasses);
    }

    const uint8_t state = static_cast<uint8_t>(turnState);
    const bool special = state == kStateSixA || state == kStateSixB;
    cam.turnTimer = special ? kStateWordSpecial : kStateWordNormal;
    return static_cast<uint32_t>(call::camera_turn_limit_near_corner(cam, limit, cam.lookAtTarget.x,
                               cam.lookAtTarget.z));
}

// camera_turn_from_ball @0C07905A: the first player is the current player of team state +88 (in state code 10: the
// player at that team's word +4), the second the current player of team state +104. When both are more than 15 from the
// ball the camera's turn mode becomes 10 with timer 120 and the result is 0, or 2730 with mode 11 when the angle to the
// ball turned by half a turn exceeds 2730 either way; a ball at negative x negates the result and adds 2 to the mode.
// Otherwise the mode becomes 14 with timer 240 and the result is camera_turn_limit_near_corner(camera, 0, +36, +44).
int32_t turn_from_ball(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kStateCodeAlternate = 10;
    constexpr float kFarFromBall = 15.0f;
    constexpr uint32_t kHalfTurn = 0xFFFF8000;  // added to the angle, then taken as a signed 16-bit value
    constexpr int32_t kMaxTurn = 2730;
    constexpr uint8_t kModeAim = 10, kModeAimClamped = 11, kModeOwn = 14, kModeMirrored = 2;
    constexpr uint32_t kAimTime = 120, kOwnTime = 240;

    const uint32_t state = load<uint32_t>(context.address + kContextState);
    const auto team_at = [&](uint32_t index) { return load<uint32_t>(context.address + kContextTeams + 4 * index); };
    const auto player_at = [&](uint32_t index) {
        return load<uint32_t>(context.address + kContextPlayers + 4 * index);
    };
    // The state record is re-read for each lookup, as the original does.
    const auto state_word = [&](uint32_t offset) {
        return load<uint32_t>(load<uint32_t>(context.address + kContextState) + offset);
    };
    const uint32_t first_field = load<uint32_t>(state + kStateCode) == kStateCodeAlternate ? kTeamPlayer : kTeamCurrent;
    const uint32_t first_index = load<uint32_t>(team_at(state_word(kStateTeamA)) + first_field);
    const uint32_t first = player_at(first_index);
    const uint32_t second = player_at(load<uint32_t>(team_at(state_word(kStateTeamB)) + kTeamCurrent));

    const uint32_t world_a = load<uint32_t>(context.address + kContextWorld);
    const float first_distance = distance_to_ball(first, load<uint32_t>(world_a + kWorldBall));
    const uint32_t world_b = load<uint32_t>(context.address + kContextWorld);
    const float second_distance = distance_to_ball(second, load<uint32_t>(world_b + kWorldBall));

    if (!(first_distance > kFarFromBall) || !(second_distance > kFarFromBall)) {
        cam.turnMode = kModeOwn;
        cam.turnTimer = kOwnTime;
        return call::camera_turn_limit_near_corner(cam, 0u, cam.lookAtTarget.x, cam.lookAtTarget.z);
    }

    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float dz = load<float>(ball + kBallZ) - load<float>(first + kPlayerZ);
    const float dx = load<float>(ball + kBallX) - load<float>(first + kPlayerX);
    const int32_t angle = static_cast<int16_t>(call::math_atan2_fixed(dx, dz));
    const int32_t turned = static_cast<int16_t>(static_cast<uint32_t>(angle) + kHalfTurn);
    cam.turnMode = kModeAim;
    cam.turnTimer = kAimTime;
    const int32_t magnitude = static_cast<int32_t>(static_cast<uint32_t>(turned >= 0 ? turned : -turned) & 0xFFFF);
    int32_t result = 0;
    if (magnitude > kMaxTurn) {
        cam.turnMode = kModeAimClamped;
        result = kMaxTurn;
    }
    const uint32_t ball_now = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
    if (0.0f > load<float>(ball_now + kBallX)) {
        result = -result;
        cam.turnMode = static_cast<int8_t>(cam.turnMode + kModeMirrored);
    }
    return result;
}

using gfx::vector_unit::planar_length_squared;

int32_t turn_limit_near_corner(camera::CameraRecord& cam, int32_t limit, float x, float z) {
    if (!(std::fabs(x) > kSideLimitX)) return limit;
    const float cornerX = x > 0.0f ? kCornerX : -kCornerX;

    const float squared = planar_length_squared(x - cornerX, z - kCornerZ);

    const uint8_t state = static_cast<uint8_t>(cam.appliedTurnMode);
    if (kCornerRadiusSquared > squared) {
        limit = kNearLimit;
        uint32_t value = kDefaultValue;
        switch (state) {
            case 6:
            case 8:
                if (cam.state == 3) value = kCornerValue;
                break;
            case 14: value = kCornerValue; break;
            case 10:
            case 11:
            case 12:
            case 13: value = kBlockedValue; break;
            default: break;
        }
        cam.turnTimer = value;
        cam.turnMode = kNearMode;
    } else {
        limit = kWideLimit;
        const bool cornerState = state == 14 || state == 10 || state == 11 || state == 12 || state == 13;
        cam.turnTimer = cornerState ? kCornerValue : kFarValue;
        cam.turnMode = kWideMode;
    }

    if (0.0f > x) {
        limit = -limit;
        cam.turnMode = static_cast<int8_t>(cam.turnMode + 2);
    }
    return limit;
}

// Turns the camera along the smoothstep curve 0C2E4970 at its tick +168 (curve_smoothstep_eval): the value
// times 65536 / 2pi is the angle. The tick advances while util_ge_u32(+172, tick) is 0; when the bytes +164 and +165
// differ the turn is requested (camera_start_turn(camera, `request`, angle)) and +165 takes +164. Returns the
// angle.
int32_t turn_along_curve(camera::CameraRecord& cam, uint32_t request) {
    constexpr uint32_t kCurve = 0x0C2E4970;           // word: the curve record
    const float kUnitsPerRadian = 0x1.45f306p+13f;   // 10430.378 (0x4622F983)
    const uint32_t tick = cam.turnTick;
    const float value = call::curve_smoothstep_eval(load<uint32_t>(kCurve), tick);
    const int32_t angle = static_cast<int32_t>(op_ftrc(value * kUnitsPerRadian));
    if (static_cast<uint8_t>(static_cast<uint32_t>(call::util_ge_u32(cam.lastTurnTick, tick))) == 0)
        cam.turnTick = tick + 1;
    if (cam.appliedTurnMode != cam.turnMode)
        call::camera_start_turn(cam, request, angle);
    cam.appliedTurnMode = cam.turnMode;
    return angle;
}

// Records the turn request: copies the word at +160 to +172, clears +168, mirrors it into the shared record the global
// pointer 0x0C2E4970 holds (word +8 = 0, word +12 = the copied value) and stores the two signed 16-bit values
// `first` and `second`, scaled by 2*pi/65536 (9.587e-5), as floats at +16 and +20 of that shared record.
void start_turn(camera::CameraRecord& cam, int32_t second, int32_t first) {
    constexpr uint32_t kSharedPointer = 0x0C2E4970;
    const float radians_per_unit = game_float(0x38C90FDA);
    const auto signed_half = [](int32_t value) {
        // Mirrors the original's "negate, keep 16 bits, negate" for negative values.
        if (value >= 0) return static_cast<int32_t>(static_cast<uint32_t>(value) & 0xFFFF);
        const uint32_t magnitude = (0u - static_cast<uint32_t>(value)) & 0xFFFF;
        return static_cast<int32_t>(0u - magnitude);
    };
    const uint32_t previous = cam.turnTimer;
    cam.lastTurnTick = previous;
    cam.turnTick = 0;
    store<uint32_t>(load<uint32_t>(kSharedPointer) + 8, 0);
    const uint32_t copied = cam.lastTurnTick;
    store<uint32_t>(load<uint32_t>(kSharedPointer) + 12, copied);
    store<float>(load<uint32_t>(kSharedPointer) + 16, static_cast<float>(signed_half(first)) * radians_per_unit);
    store<float>(load<uint32_t>(kSharedPointer) + 20, static_cast<float>(signed_half(second)) * radians_per_unit);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C078E6C, camera_turn_heading, game::camera::turn_heading)
VS2_GAME_FUNCTION(0x0C0791DC, camera_turn_from_owner_heading, game::camera::turn_from_owner_heading)
VS2_GAME_FUNCTION(0x0C07905A, camera_turn_from_ball, game::camera::turn_from_ball)
VS2_GAME_FUNCTION(0x0C079298, camera_turn_limit_near_corner, game::camera::turn_limit_near_corner)
VS2_GAME_FUNCTION(0x0C079448, camera_turn_along_curve, game::camera::turn_along_curve)
VS2_GAME_FUNCTION(0x0C0793E0, camera_start_turn, game::camera::start_turn)
