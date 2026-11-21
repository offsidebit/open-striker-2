// The motion step of the objects driven by the model code (mode word at +0x3B18): speed (+80) along a binary
// heading (+76), a value advanced each step (+84) and two damped values (+68, +72). What the objects are is not
// established; the per-mode helpers 0C0746DA, 0C07481E and 0C074A82 (below) keep the position inside per-mode
// limits and turn the velocity around at them.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::gfx {
namespace {

class MotionObject : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float x() const { return load<float>(at(44)); }          // position: x (along the pitch), height, z (across)
    void set_x(float v) const { store<float>(at(44), v); }
    float height() const { return load<float>(at(48)); }
    void set_height(float v) const { store<float>(at(48), v); }
    float z() const { return load<float>(at(52)); }
    void set_z(float v) const { store<float>(at(52), v); }
    float damped_a() const { return load<float>(at(68)); }
    void set_damped_a(float v) const { store<float>(at(68), v); }
    float damped_b() const { return load<float>(at(72)); }
    void set_damped_b(float v) const { store<float>(at(72), v); }
    uint32_t heading() const { return load<uint32_t>(at(76)); }   // binary angle, low 16 bits used
    void set_heading(uint32_t v) const { store<uint32_t>(at(76), v); }
    float speed() const { return load<float>(at(80)); }
    void set_speed(float v) const { store<float>(at(80), v); }
    float value() const { return load<float>(at(84)); }
    void set_value(float v) const { store<float>(at(84), v); }
    float push_x() const { return load<float>(at(0x3B0C)); }      // added to the sine component (mode 4)
    float push_value() const { return load<float>(at(0x3B10)); }  // added to +84 (mode 1)
    float push_y() const { return load<float>(at(0x3B14)); }      // added to the cosine component (modes 2, 3)
    int32_t mode() const { return load<int32_t>(at(0x3B18)); }
    int32_t limit_mode() const { return load<int32_t>(at(0x3B1C)); }   // 2: the limit helpers bounce harder
};

constexpr float kDamping = 0x1.e66666p-1f;    // 0.95 (0x3F733333)
constexpr float kMinimumSquare = 0x1.ad7f28p-24f;   // 1e-7 (0x33D6BF94): below it the speed is 0
constexpr float kNegativeZero = -0.0f;        // added to the heading arguments, as the original does

void damp_speed(MotionObject object) {
    object.set_value(object.value() * kDamping);
    object.set_speed(object.speed() * kDamping);
}

// Constants of the per-mode limit helpers (0C0746DA, 0C07481E, 0C074A82). Their values (a line at |x| = 52.5,
// |z| about 3.66, a height about 2.44, an inset of 0.114) suggest the goal and its net, with the object a ball of
// radius 0.114; the code itself only clamps the position into boxes and turns velocity components around.
constexpr float kLimitLineX = -52.5f;                  // subtracted from |x| (the box starts at |x| = 52.5)
constexpr float kLimitMinimum = 0x1.999998p-4f;        // 0.099999994 (0x3DCCCCCC): smallest band half-width
constexpr float kBounceStrong = 0x1.333332p-1f;        // 0.59999996 (0x3F199999)
constexpr float kBounceWeak = 0x1.999998p-3f;          // 0.19999999 (0x3E4CCCCC)
constexpr int32_t kLimitModeStrong = 2;
constexpr float kNearX = 0x1.A3E9A2p+5f;               // 52.489079 (0x4251F4D1)
constexpr float kSlopeDivisor = -0x1.4C415Ep+1f;       // -2.5957448 (0xC02620AF): x limit moves by height / this
constexpr float kInset = 0x1.D3458Cp-4f;               // 0.11408 (0x3DE9A2C6): lowest height, side inset
constexpr float kHighest = 0x1.29B7BCp+1f;             // 2.3259196 (0x4014DBDE)
constexpr float kInnerZ = 0x1.C5E0B2p+1f;              // 3.5459197 (0x4062F059)

// The originals' clamp: below `low` it becomes `low`, otherwise above `high` it becomes `high` (a NaN stays).
template <typename Set>
void clamp_into(float value, float low, float high, Set set) {
    if (low > value) {
        set(low);
    } else if (value > high) {
        set(high);
    }
}

float bounce_factor(MotionObject object) {
    return object.limit_mode() == kLimitModeStrong ? kBounceStrong : kBounceWeak;
}

// Speed from the velocity components (b * b added to the rounded a * a, as the original's fmac), and the heading
// from the context's heading function (first word of the current object), stored as a 16-bit binary angle.
float speed_from(float a, float b) {
    const float square = b * b + a * a;
    return kMinimumSquare > square ? 0.0f : std::sqrt(square);
}

void store_heading(ContextPointer context, MotionObject object, float x, float y) {
    const uint32_t heading_function = load<uint32_t>(context.address);
    const uint32_t angle = call_game<uint32_t>(heading_function, context, x + kNegativeZero, y + kNegativeZero);
    object.set_heading(static_cast<uint16_t>(angle));
}

// The velocity along the heading, as the originals compute it: fsca's sine and cosine written to two stack words
// (`frame[0]`, `frame[4]`) and scaled there by the speed. Returns {sine part, cosine part}.
math::SineCosine velocity_on_stack(const GuestFrame& frame, MotionObject object) {
    const float speed = object.speed();
    const math::SineCosine direction = math::fsca_sin_cos(object.heading());
    store<float>(frame[0], direction.sin);
    store<float>(frame[4], direction.cos);
    store<float>(frame[0], load<float>(frame[0]) * speed);
    store<float>(frame[4], load<float>(frame[4]) * speed);
    return {load<float>(frame[0]), load<float>(frame[4])};
}

}  // namespace

// Mode 1 limits: x is kept within [52.489, 53.761] on its own side, z within +-3.546, and the height is kept off
// a band around 2.44 whose half-width narrows quadratically with the depth past |x| = 53.25 and with |z| (never
// below 0.1): with the push at +0x3B10 not negative the height may not be below the band, with it negative not
// above it. When the height is moved, a value (+84) moving the other way is turned around and +84 and the speed
// are scaled (by 0.6 upwards, 0.2 downwards).
void obj_motion_limit_vertical(uint32_t object_address) {
    constexpr float kDepthInset = 0.75f;
    constexpr float kOuterX = 0x1.AE165Cp+5f;          // 53.760918 (0x42570B2E)
    constexpr float kBandWidth = 0x1.333332p-1f;       // 0.59999996 (0x3F199999)
    constexpr float kDepthCurve = 0x1.111110p+0f;      // 1.0666666 (0x3F888888)
    constexpr float kAcrossCurve = 0x1.6EED2Cp-5f;     // 0.044790827 (0x3D377696)
    constexpr float kBandCentre = 0x1.3851EAp+1f;      // 2.4399998 (0x401C28F5)
    const MotionObject object(object_address);

    const bool negative_side = 0.0f > object.x();
    const float x_min = negative_side ? -kOuterX : kNearX;
    const float x_max = negative_side ? -kNearX : kOuterX;
    const float depth = (std::fabs(object.x()) - kDepthInset) + kLimitLineX;
    float by_depth = -(depth * depth * kDepthCurve) + kBandWidth;
    const float z = object.z();
    float by_across = -(z * z * kAcrossCurve) + kBandWidth;
    if (kLimitMinimum > by_depth) by_depth = kLimitMinimum;
    if (kLimitMinimum > by_across) by_across = kLimitMinimum;
    const float half_width = by_across > by_depth ? by_depth : by_across;
    const float band_low = kBandCentre - half_width;
    const float band_high = half_width + kBandCentre;

    clamp_into(object.x(), x_min, x_max, [&](float v) { object.set_x(v); });

    // The push is re-read for the second test even when the first one failed, as the original does.
    bool moved = false;
    if (!(0.0f > object.push_value()) && band_low > object.height()) {
        object.set_height(band_low);
        if (0.0f > object.value()) {
            object.set_value(std::fabs(object.value()) * kBounceStrong);
            object.set_speed(object.speed() * kBounceStrong);
        }
        moved = true;
    }
    if (!moved && 0.0f > object.push_value() && object.height() > band_high) {
        object.set_height(band_high);
        if (object.value() > 0.0f) {
            object.set_value(-(std::fabs(object.value()) * kBounceWeak));
            object.set_speed(object.speed() * kBounceWeak);
        }
    }

    clamp_into(object.z(), -kInnerZ, kInnerZ, [&](float v) { object.set_z(v); });
}

// Modes 2/3 limits: x is kept between 52.489 and a limit that recedes with the height (54.701 + height / -2.596),
// on its own side; the height within [0.114, 2.326]; and z off a band around +-3.66 (by the sign of z) whose
// half-width depends on the depth past the x box's middle and on the height (with +0x3B1C = 2 and a height below
// 0.5, a variant scaled by 0.3). The z push (+0x3B14) picks the side of the band; when z is moved and the z
// velocity points the other way, it is turned around and the velocity and +84 scaled by the bounce factor.
// Speed and heading are then recomputed from the velocity.
void obj_motion_limit_side(ContextPointer context, uint32_t object_address) {
    constexpr float kFarX = 0x1.B59B7Ap+5f;            // 54.700916 (0x425ACDBD)
    constexpr float kLowVariantHeight = 0.5f;
    constexpr float kLowVariantScale = 0x1.333332p-2f;   // 0.29999998 (0x3E999999)
    constexpr float kHeightCurve = 0x1.57FE5Cp-3f;     // 0.16796562 (0x3E2BFF2E)
    constexpr float kEdgeZ = 0x1.D47AE0p+1f;           // 3.6599998 (0x406A3D70)
    constexpr uint32_t kFrameBytes = 28;   // a saved register, three saved floats, pr and the velocity words
    const MotionObject object(object_address);
    GuestFrame frame(kFrameBytes);

    const float bounce = bounce_factor(object);
    float x_min, x_max;
    if (0.0f > object.x()) {
        x_max = -kNearX;
        x_min = -(object.height() / kSlopeDivisor) + -kFarX;
    } else {
        x_min = kNearX;
        x_max = object.height() / kSlopeDivisor + kFarX;
    }
    const float half_depth = 0.5f * std::fabs(x_min - x_max) + kInset;
    float curve = -1.0f / (half_depth * half_depth);
    float by_depth, by_height;
    if (object.limit_mode() == kLimitModeStrong && kLowVariantHeight > object.height()) {
        const float depth = (std::fabs(object.x()) - half_depth) + kLimitLineX;
        const float height = object.height();
        curve = curve * depth;
        by_depth = (depth * curve + 1.0f) * kLowVariantScale;
        by_height = (-(height * height * kHeightCurve) + 1.0f) * kLowVariantScale;
    } else {
        const float depth = (std::fabs(object.x()) - half_depth) + kLimitLineX;
        const float height = object.height();
        curve = curve * depth;
        by_depth = depth * curve + 1.0f;
        by_height = -(height * height * kHeightCurve) + 1.0f;
    }
    if (kLimitMinimum > by_depth) by_depth = kLimitMinimum;
    if (kLimitMinimum > by_height) by_height = kLimitMinimum;
    const float half_width = by_height > by_depth ? by_depth : by_height;
    const float edge = 0.0f > object.z() ? -kEdgeZ : kEdgeZ;
    const float band_low = edge - half_width;
    const float band_high = half_width + edge;

    const math::SineCosine velocity = velocity_on_stack(frame, object);
    float along = velocity.sin, across = velocity.cos;
    clamp_into(object.x(), x_min, x_max, [&](float v) { object.set_x(v); });
    clamp_into(object.height(), kInset, kHighest, [&](float v) { object.set_height(v); });

    bool moved = false;
    if (!(0.0f > object.push_y()) && band_low > object.z()) {
        object.set_z(band_low);
        if (0.0f > across) {
            along = along * bounce;
            object.set_value(object.value() * bounce);
            across = std::fabs(across) * bounce;
        }
        moved = true;
    }
    if (!moved && 0.0f > object.push_y() && object.z() > band_high) {
        object.set_z(band_high);
        if (across > 0.0f) {
            const float turned = std::fabs(across) * bounce;
            along = along * bounce;
            object.set_value(object.value() * bounce);
            across = -turned;
        }
    }

    object.set_speed(speed_from(along, across));
    store_heading(context, object, along, across);
}

// Mode 4 limits: the height within [0.114, 2.326] and z within +-3.546; x off a band around the line
// 54.815 + height / -2.596 (on its own side) whose half-width narrows quadratically with z and the height (never
// below 0.1). The x push (+0x3B0C) picks the side of the band; when x is moved and the x velocity points the other
// way, it is turned around, the z velocity scaled by the bounce factor and +84 set to its scaled magnitude with
// the sign given by the side of x. Speed and heading are then recomputed from the velocity.
void obj_motion_limit_back(ContextPointer context, uint32_t object_address) {
    constexpr float kBandWidth = 1.5f;
    constexpr float kAcrossCurve = 0x1.CAA87Ap-4f;     // 0.11197708 (0x3DE5543D)
    constexpr float kHeightCurve = 0x1.01FEC4p-2f;     // 0.25194842 (0x3E80FF62)
    constexpr float kBackX = 0x1.B6851Ep+5f;           // 54.815 (0x425B428F)
    constexpr uint32_t kFrameBytes = 28;   // a saved register, three saved floats, pr and the velocity words
    const MotionObject object(object_address);
    GuestFrame frame(kFrameBytes);

    const float bounce = bounce_factor(object);
    const float z = object.z();
    float by_across = -(z * z * kAcrossCurve) + kBandWidth;
    const float height = object.height();
    float by_height = -(height * height * kHeightCurve) + kBandWidth;
    if (kLimitMinimum > by_across) by_across = kLimitMinimum;
    if (kLimitMinimum > by_height) by_height = kLimitMinimum;
    const float half_width = by_height > by_across ? by_across : by_height;
    float band_low, band_high;
    if (0.0f > object.x()) {
        const float back = -(object.height() / kSlopeDivisor);
        band_low = (back - half_width) + -kBackX;
        band_high = (back + half_width) + -kBackX;
    } else {
        const float back = object.height() / kSlopeDivisor;
        band_low = (back - half_width) + kBackX;
        band_high = (back + half_width) + kBackX;
    }

    const math::SineCosine velocity = velocity_on_stack(frame, object);
    float along = velocity.sin, across = velocity.cos;
    // +84 becomes the scaled magnitude, negative when `negative` holds.
    const auto set_scaled_value = [&](bool negative) {
        const float scaled = std::fabs(object.value()) * bounce;
        object.set_value(negative ? -scaled : scaled);
    };

    bool moved = false;
    if (!(0.0f > object.push_x()) && band_low > object.x()) {
        object.set_x(band_low);
        if (0.0f > along) {
            along = std::fabs(along) * bounce;
            const bool x_negative = 0.0f > object.x();
            across = across * bounce;
            set_scaled_value(x_negative);
        }
        moved = true;
    }
    if (!moved && 0.0f > object.push_x() && object.x() > band_high) {
        object.set_x(band_high);
        if (along > 0.0f) {
            const float turned = std::fabs(along) * bounce;
            const bool x_negative = 0.0f > object.x();
            along = -turned;
            across = across * bounce;
            set_scaled_value(!x_negative);
        }
    }

    clamp_into(object.height(), kInset, kHighest, [&](float v) { object.set_height(v); });
    clamp_into(object.z(), -kInnerZ, kInnerZ, [&](float v) { object.set_z(v); });
    object.set_speed(speed_from(along, across));
    store_heading(context, object, along, across);
}

// One motion step of `object` (`context` is the current object, whose first word is the heading function, an
// atan2 on two floats). Mode 1 advances +84 by its push and damps +84/+80 unless push and new value agree in sign;
// modes 2/3 and 4 add their push to the cosine resp. sine component of the velocity, recompute speed and heading
// from it and damp unless push and component agree in sign. In modes 1-4, +68 and +72 are then damped as well.
void obj_update_motion(ContextPointer context, uint32_t object_address) {
    constexpr uint32_t kForceMode1 = 0x0C0746DA, kForceMode23 = 0x0C07481E, kForceMode4 = 0x0C074A82;
    constexpr uint32_t kFrameBytes = 48;   // a saved register, four saved floats, pr and the velocity locals
    const MotionObject object(object_address);
    GuestFrame frame(kFrameBytes);
    const auto set_heading = [&](float x, float y) {
        const uint32_t heading_function = load<uint32_t>(context.address);
        const uint32_t angle = call_game<uint32_t>(heading_function, context, x + kNegativeZero, y + kNegativeZero);
        object.set_heading(static_cast<uint16_t>(angle));
    };
    const auto speed_of = [](float a, float b) {   // the original's fmac: b * b added to the rounded a * a
        const float square = b * b + a * a;
        return kMinimumSquare > square ? 0.0f : std::sqrt(square);
    };

    if (object.mode() == 1) {
        call_game(kForceMode1, object_address);
        const float value = object.value() + object.push_value();
        object.set_value(value);
        if (!(object.push_value() * value > 0.0f)) damp_speed(object);
    } else if (object.mode() == 3 || object.mode() == 2) {
        call_game(kForceMode23, object_address);
        const math::SineCosine direction = math::fsca_sin_cos(object.heading());
        const float speed = object.speed();
        store<float>(frame[16], direction.sin);
        store<float>(frame[20], direction.cos);
        store<float>(frame[16], load<float>(frame[16]) * speed);
        store<float>(frame[20], load<float>(frame[20]) * speed);
        store<float>(frame[4], load<float>(frame[16]));
        const float x = load<float>(frame[4]);
        const float y = load<float>(frame[20]) + object.push_y();
        object.set_speed(speed_of(x, y));
        set_heading(load<float>(frame[4]), y);
        if (!(object.push_y() * y > 0.0f)) damp_speed(object);
    } else if (object.mode() == 4) {
        call_game(kForceMode4, object_address);
        const math::SineCosine direction = math::fsca_sin_cos(object.heading());
        const float speed = object.speed();
        store<float>(frame[8], direction.sin);
        store<float>(frame[12], direction.cos);
        store<float>(frame[8], load<float>(frame[8]) * speed);
        store<float>(frame[12], load<float>(frame[12]) * speed);
        const float x = load<float>(frame[8]) + object.push_x();
        store<float>(frame[0], load<float>(frame[12]));
        const float y = load<float>(frame[0]);
        object.set_speed(speed_of(x, y));
        set_heading(x, load<float>(frame[0]));
        if (!(object.push_x() * x > 0.0f)) damp_speed(object);
    } else {
        return;
    }
    object.set_damped_a(object.damped_a() * kDamping);
    object.set_damped_b(object.damped_b() * kDamping);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C07452C, obj_update_motion, game::gfx::obj_update_motion)
VS2_GAME_FUNCTION(0x0C0746DA, goal_net_limit_roof, game::gfx::obj_motion_limit_vertical)
VS2_GAME_FUNCTION(0x0C07481E, goal_net_limit_side, game::gfx::obj_motion_limit_side)
VS2_GAME_FUNCTION(0x0C074A82, goal_net_limit_back, game::gfx::obj_motion_limit_back)
