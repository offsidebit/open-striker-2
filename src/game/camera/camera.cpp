// Small camera helpers: the zone test used when classifying the camera's
// target, two per-state parameters read off a player-like record, and the
// focal length.
//
// The record passed to the state helpers is the one the player code works on
// (callers in player_04/player_12 pass their player record); the bytes at
// +0xCC and +0xCD are state codes whose individual meanings are not
// established, so they are named neutrally.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::camera {
namespace {

class StateRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint8_t state() const { return load<uint8_t>(at(0xCC)); }       // main state code
    uint8_t substate() const { return load<uint8_t>(at(0xCD)); }    // secondary state code
    uint32_t parameter_address() const { return at(0x58); }         // float written by pick_parameter
};

// The game's own constants. -4.3 is stored one unit in the last place nearer
// zero than the nearest float (0xC0899999, not 0xC089999A), so it is written in
// hex; 13.2 (0x41533333) is the nearest float and is written in hex alongside.
constexpr float kParamGroupA = -5.0f;    // states 24, 25, 7, 26
constexpr float kParamState23 = 18.0f;
constexpr float kParamState4 = 0x1.A66666p+3f;    // 13.2
constexpr float kParamState29 = -0x1.133332p+2f;  // -4.3 (0xC0899999)
constexpr float kParamDefault = 4.0f;
constexpr float kParamSub7Flagged = 15.0f;
constexpr float kParamSub7 = 10.0f;

// Non-zero selects kParamSub7Flagged; its meaning is unknown.
constexpr uint32_t kSub7Flag = 0x0C2E677C;

}  // namespace

// camera_outside_zone: whether |x| lies beyond the parabola
// 0.00519 * y^2 + 31.07 (the multiply-add as the original's fmac: two roundings).
int32_t outside_zone(float x, float y) {
    constexpr float kCurvature = 0x1.5426F8p-8f;    // 0x3BAA137C, ~0.00519
    constexpr float kHalfWidth = 0x1.F11EB8p+4f;    // 0x41F88F5C, 31.07
    const float limit = kCurvature * (y * y) + kHalfWidth;
    return std::fabs(x) > limit;
}

// camera_pick_state_param: sets the record's float parameter from its state, then
// overrides it for substates 5 (zero) and 7 (one of two values chosen by a
// global flag).
void pick_parameter(uint32_t recordAddress) {
    const StateRecord record(recordAddress);
    float value;
    switch (record.state()) {
    case 24: case 25: case 7: case 26:
        value = kParamGroupA;
        break;
    case 23:
        value = kParamState23;
        break;
    case 4:
        value = kParamState4;
        break;
    case 29:
        value = kParamState29;
        break;
    default:
        value = kParamDefault;
        break;
    }
    store<float>(record.parameter_address(), value);

    constexpr uint8_t kSubstateNoParameter = 5, kSubstateFlagged = 7;
    if (record.substate() == kSubstateNoParameter) {
        store<float>(record.parameter_address(), 0.0f);
    } else if (record.substate() == kSubstateFlagged) {
        const bool flagged = load<uint32_t>(kSub7Flag) != 0;
        store<float>(record.parameter_address(), flagged ? kParamSub7Flagged : kParamSub7);
    }
}

// camera_state_limit: a limit chosen from the record's states: 700 in state 4, 200
// while the substate is 0, 400 in states 24, 25, 7, 26, 28 and 250 otherwise.
int32_t state_limit(uint32_t recordAddress) {
    constexpr int32_t kLimitState4 = 700, kLimitIdle = 200, kLimitGroup = 400, kLimitDefault = 250;
    const StateRecord record(recordAddress);
    if (record.state() == 4) return kLimitState4;
    if (record.substate() == 0) return kLimitIdle;
    switch (record.state()) {
    case 24: case 25: case 7: case 26: case 28:
        return kLimitGroup;
    default:
        return kLimitDefault;
    }
}

// camera_get_focal: the current focal length, kept in a global.
float focal_length() {
    constexpr uint32_t kFocalLength = 0x0C361F70;
    return load<float>(kFocalLength);
}

// camera_basis_update: rebuilds the camera basis. Transposes the current
// matrix, transforms two directions through it (into the vectors at 0C18A8D0
// and 0C18A8E0, from the vectors at 0C1BED08+16 and 0C1BED08) and scales the
// vector at 0C1BED08 to the length 436.5, then transposes the matrix back.
void basis_update() {
    constexpr uint32_t kMatrixTranspose = 0x0C029F00, kTransformDirection = 0x0C028790, kScaleToLength = 0x0C02A100;
    constexpr uint32_t kBasis = 0x0C1BED08;
    constexpr uint32_t kOutputA = 0x0C18A8D0, kOutputB = 0x0C18A8E0;
    constexpr uint32_t kSecondVector = 16;
    constexpr float kBasisLength = 436.5f;
    // The original keeps the basis address in its context register for the
    // three middle calls (not for the transposes).
    const ContextPointer basis{kBasis};
    {
        GuestFrame frame(8);    // saved r14 and pr
        call_game(kMatrixTranspose);
        call_game(kTransformDirection, basis, kOutputA, kBasis + kSecondVector);
        call_game(kTransformDirection, basis, kOutputB, kBasis);
        call_game(kScaleToLength, basis, kBasis, kBasis, kBasisLength);
    }
    tail_call_game(kMatrixTranspose);
}

// camera_aim_at_point: aims at the point (x, z) from entry `index` of the table of
// 12-byte entries at 0C2E490C (x at +0, a height at +4, z at +8). Writes the
// two 16-bit angles at 0C2E4944 and 0C2E4946 and returns a distance zone:
// 0 and default angles when the byte at 0C2E48F8 is zero, -1 when the point
// is farther than 90, otherwise the distance divided by 14 (at most 6). The
// angles come from the function whose address is the first word of the
// context object, called as (a, b) -> 16-bit angle.
int32_t aim_at_point(ContextPointer context, int32_t index, float x, float z) {
    constexpr uint32_t kEnabled = 0x0C2E48F8, kBaseAngles = 0x0C2E48FA;
    constexpr uint32_t kYaw = 0x0C2E4944, kPitch = 0x0C2E4946;
    constexpr uint32_t kTable = 0x0C2E490C, kEntrySize = 12;
    constexpr uint32_t kDefaultPitchBias = 32768, kDefaultYawBias = 49152;
    constexpr float kMinimumDistanceSquared = 9.9999994e-08f;    // 0x33D6BF94
    constexpr float kMaxDistance = 90.0f, kZoneScale = 0.07142857f;    // 1/14, 0x3D924924
    constexpr int32_t kLastZone = 6, kTooFar = -1;
    GuestFrame frame(24);   // saved fr12..fr15, pr and the copy of x
    store<float>(frame[0], x);

    if (load<int8_t>(kEnabled) == 0) {
        store<uint16_t>(kPitch, static_cast<uint16_t>(load<int16_t>(kBaseAngles) + kDefaultPitchBias));
        store<uint16_t>(kYaw, static_cast<uint16_t>(load<int16_t>(kBaseAngles + 2) + kDefaultYawBias));
        return 0;
    }
    const uint32_t entryIndex = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(index)));
    const uint32_t entry = kTable + kEntrySize * entryIndex;
    const float entryHeight = load<float>(entry + 4);
    const float entryZ = load<float>(entry + 8);
    const float entryX = load<float>(entry);
    const float dz = z - entryZ;
    const float dx = x - entryX;
    const float squared = dx * dx + dz * dz;    // dz*dz first, then dx*dx added (fmac)
    const float distance = kMinimumDistanceSquared > squared ? 0.0f : std::sqrt(squared);
    if (distance > kMaxDistance) return kTooFar;

    const uint32_t angle_function = load<uint32_t>(context.address);
    const int32_t yaw = call_game<int32_t>(angle_function, context, distance, entryHeight);
    store<uint16_t>(kYaw, static_cast<uint16_t>(0u - static_cast<uint32_t>(static_cast<int16_t>(yaw))));
    const int32_t pitch = call_game<int32_t>(angle_function, context, entryX - x, entryZ - z);
    store<uint16_t>(kPitch, static_cast<uint16_t>(static_cast<int16_t>(pitch)));
    const int32_t zone = static_cast<int32_t>(op_ftrc(distance * kZoneScale));
    return zone >= kLastZone + 1 ? kLastZone : zone;
}

// camera_set_fov: sets the field of view (in 1/65536 turns). When it differs
// from the current one it is stored; for a value between 0 and half a turn
// (exclusive) the focal length 320 / tan(fov / 2) is recomputed. The "changed"
// bit 0x40 of the camera flags is raised and the value copied to 0C362288.
void set_fov(int32_t fov) {
    constexpr uint32_t kCamera = 0x0C361F3C;
    constexpr uint32_t kFlags = 0x00, kStoredFov = 0x30, kFocal = 0x34;
    constexpr uint32_t kFovMirror = 0x0C362288, kTan = 0x0C027970;
    constexpr int32_t kHalfTurn = 32768;
    constexpr uint32_t kFovChanged = 0x40;
    constexpr float kScreenHalfWidth = 320.0f;
    GuestFrame frame(12);   // saved r12, r13 and pr
    if (load<int32_t>(kCamera + kStoredFov) == fov) return;
    store<int32_t>(kCamera + kStoredFov, fov);
    if (fov > 0 && fov < kHalfTurn) {
        const float tangent = call_game<float>(kTan, static_cast<uint32_t>(fov >> 1));
        store<float>(kCamera + kFocal, kScreenHalfWidth / tangent);
    }
    store<uint32_t>(kCamera + kFlags, load<uint32_t>(kCamera + kFlags) | kFovChanged);
    store<int32_t>(kFovMirror, fov);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C07A436, camera_outside_zone, game::camera::outside_zone)
VS2_GAME_FUNCTION(0x0C0BA036, camera_pick_state_param, game::camera::pick_parameter)
VS2_GAME_FUNCTION(0x0C0BA23E, camera_state_limit, game::camera::state_limit)
VS2_GAME_FUNCTION(0x0C1147B6, camera_get_focal, game::camera::focal_length)
VS2_GAME_FUNCTION(0x0C02BB10, camera_basis_update, game::camera::basis_update)
VS2_GAME_FUNCTION(0x0C0DCB08, camera_aim_at_point, game::camera::aim_at_point)
VS2_GAME_FUNCTION(0x0C11476A, camera_set_fov, game::camera::set_fov)
