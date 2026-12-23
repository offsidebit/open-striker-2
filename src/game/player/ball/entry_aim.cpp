// The aim point of a ball AI record's current entry: player_polar_point_around_world_ref(record, heading, radius)
// with a heading derived from the record's heading word (+148) and a radius derived from the entry speed. The
// derivation depends on the action descriptor (+136): a curved descriptor (non-zero coefficients at +28 and +32)
// with entry code 5, 11 or 6 turns the heading by a quadratic of the speed; four fixed descriptors turn it by
// their own quadratics (two of them also clamp the radius between 0.5 and the speed); any other aims straight at
// the speed's distance. Coefficients are the game's; their physical meaning is not established.
#include "abi.h"
#include "guest.h"
#include "player/ball/functions.h"

namespace vs2::game::player {
namespace {

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;  // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kAction = 136;      // word: pointer to the current action descriptor
constexpr uint32_t kHeading = 148;     // word: base heading
constexpr uint32_t kTurnScale = 156;   // float: scales the fixed descriptors' turn
constexpr uint32_t kCurveSign = 174;   // s8: scales the curved descriptor's turn

// Entry of the ball AI record.
constexpr uint32_t kEntrySpeed = 8;  // float
constexpr uint32_t kEntryCode = 37;  // u8: the ball action code

// Action descriptor.
constexpr uint32_t kCurveA = 28, kCurveB = 32;                       // floats: zero means "not curved"
constexpr uint32_t kTurnSquare = 36, kTurnLinear = 40, kTurnBase = 44;  // floats

// World.
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kWorldMode = 14680;  // s8: 1 shortens the radius by 3 instead of 4

constexpr uint32_t kActionTable = 0x0C135AE4;
constexpr uint32_t kActionQuickA = kActionTable + 10368, kActionQuickB = kActionTable + 10464;
constexpr uint32_t kActionClampedTurn = kActionTable + 7680, kActionClamped = kActionTable + 7584;
constexpr uint8_t kCodeCurveA = 5, kCodeCurveB = 11, kCodeCurveC = 6;

// heading + trunc(scale * (linear * v - square * v * v + base)), as a 16-bit heading.
uint32_t turned_heading(uint32_t record, float v, float linear, float square, float base) {
    const float poly = v * linear - (v * v) * square + base;
    return (op_ftrc(load<float>(record + kTurnScale) * poly) + load<uint32_t>(record + kHeading)) & 0xFFFF;
}

// The speed shortened by 5% and by 3 (world mode 1) or 4, clamped between 0.5 and the speed.
float clamped_radius(uint32_t entry, ContextPointer context) {
    constexpr float kShrink = 0x1.999998p-5f;  // game value 0.049999997
    constexpr float kOffsetMode1 = -3.0f, kOffsetOther = -4.0f;
    constexpr float kFloor = 0.5f;
    const bool mode1 = load<int8_t>(load<uint32_t>(context.address + kContextWorld) + kWorldMode) == 1;
    const float speed = load<float>(entry + kEntrySpeed);
    float radius = (speed - speed * kShrink) + (mode1 ? kOffsetMode1 : kOffsetOther);
    const float limit = load<float>(entry + kEntrySpeed);
    if (kFloor > limit) {
        if (limit > radius) {
            radius = limit;
        } else if (radius > kFloor) {
            radius = kFloor;
        }
    } else {
        if (kFloor > radius) {
            radius = kFloor;
        } else if (radius > limit) {
            radius = limit;
        }
    }
    return radius;
}

}  // namespace

// ball_aim_entry_point: sets the aim point (see the file comment). Returns 1 for a curved descriptor with entry code 6,
// else 0.
int32_t aim_entry_point(uint32_t record, ContextPointer context) {
    const SavedMacl savedMacl;
    GuestFrame frame(20);  // three saved registers, the return address and MACL
    const uint32_t entry = record + kEntrySize * load<uint8_t>(record + kEntryIndex);
    const uint8_t code = static_cast<uint8_t>(load<int8_t>(entry + kEntryCode));
    const uint32_t curved = load<uint32_t>(record + kAction);
    if (load<float>(curved + kCurveA) != 0.0f && load<float>(curved + kCurveB) != 0.0f &&
        (code == kCodeCurveA || code == kCodeCurveB || code == kCodeCurveC)) {
        const int32_t sign = load<int8_t>(record + kCurveSign);
        const uint32_t action = load<uint32_t>(record + kAction);
        const float speed = load<float>(entry + kEntrySpeed);
        const float square = load<float>(action + kTurnSquare) * speed;
        const float linear = load<float>(action + kTurnLinear) * speed;
        const float curve = speed * square + linear + load<float>(action + kTurnBase);
        const uint32_t heading =
            (op_ftrc(static_cast<float>(sign) * curve) + load<uint32_t>(record + kHeading)) & 0xFFFF;
        call::player_polar_point_around_world_ref(record, heading, speed);
        return load<uint8_t>(entry + kEntryCode) == kCodeCurveC ? 1 : 0;
    }

    const uint32_t action = load<uint32_t>(record + kAction);
    constexpr float kUnit = 1.0f;  // the quick descriptors scale the speed by 1.0 first
    if (action == kActionQuickA) {
        constexpr float kLinear = 6.0f, kSquare = 0x1.100000p-4f, kBase = 0.25f;  // kSquare = 0.06640625
        const float v = load<float>(entry + kEntrySpeed) * kUnit;
        call::player_polar_point_around_world_ref(record, turned_heading(record, v, kLinear, kSquare, kBase), v);
    } else if (action == kActionQuickB) {
        constexpr float kLinear = 5.0f, kSquare = 0x1.600000p-5f, kBase = 8.75f;  // kSquare = 0.04296875
        const float v = load<float>(entry + kEntrySpeed) * kUnit;
        call::player_polar_point_around_world_ref(record, turned_heading(record, v, kLinear, kSquare, kBase), v);
    } else if (action == kActionClampedTurn) {
        constexpr float kLinear = 0x1.8E2614p+3f;  // game value 12.4421482
        constexpr float kSquare = 0x1.FBC4C2p-4f;  // game value 0.12396694
        constexpr float kBase = 0x1.D9EAD6p+3f;  // game value 14.8099165
        constexpr float kHalf = 0.5f;
        const float v = clamped_radius(entry, context);
        const float poly = v * kLinear - (v * v) * kSquare + kBase;
        const uint32_t turn = op_ftrc(load<float>(record + kTurnScale) * poly * kHalf);
        call::player_polar_point_around_world_ref(record, (turn + load<uint32_t>(record + kHeading)) & 0xFFFF, v);
    } else if (action == kActionClamped) {
        const float v = clamped_radius(entry, context);
        call::player_polar_point_around_world_ref(record, load<uint32_t>(record + kHeading), v);
    } else {
        call::player_polar_point_around_world_ref(record, load<uint32_t>(record + kHeading),
                                                  load<float>(entry + kEntrySpeed));
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B19A4, ball_aim_entry_point, game::player::aim_entry_point)
