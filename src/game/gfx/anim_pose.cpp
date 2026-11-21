// Evaluating a model's animation channels at a point in time.
//
// The animation header (pointer at +100 of the model) holds three pointers - per-channel key counts (bytes),
// key times (bytes when the animation is at most 255 frames long, else 16-bit words) and key values (floats) -
// followed by one type byte per channel. Times are frames in 8.8 fixed point; the first, implicit key is at frame
// 1 and the last at the animation length (u16 at +70 of the model). Channel types: 0 = always zero, 1 = constant
// (one value), 2 = linear keys (count + 2 values), anything else = Hermite keys (value and two tangents per key,
// 3 * count + 4 floats).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr float kTwoPow32 = 4294967296.0f;   // 0x4F800000: turns a signed conversion into an unsigned one

// Unsigned 32-bit value to float, the way the original does it (signed conversion, 2^32 added when negative).
float unsigned_to_float(uint32_t value) {
    const float converted = static_cast<float>(static_cast<int32_t>(value));
    return 0.0f > converted ? converted + kTwoPow32 : converted;
}

}  // namespace

// Writes the value of each channel of `model`'s animation at `time` to `out` (one float per channel; 3 channels
// when `mode` is 2, else 69). For key channels the keys are searched for the first one at or after `time`: an
// exact hit takes that key's value, otherwise the value is interpolated between the previous key (or frame 1)
// and that key (or the animation's end). Unless `mode` is 2, the eleven rotation channels of the model's pose
// (+212) are then offset by half a turn (32768) and five of them negated.
void anim_evaluate_pose(uint32_t model, uint32_t time, uint32_t out, int32_t mode) {
    constexpr int32_t kRootOnly = 2;
    constexpr int32_t kRootChannels = 3, kAllChannels = 69;
    constexpr uint32_t kShortAnimation = 255;   // up to this length, key times are bytes
    constexpr uint32_t kFirstKeyTime = 1 << 8;
    enum : uint8_t { kZero = 0, kConstant = 1, kLinear = 2 };
    enum : uint8_t { kBetweenKeys = 0, kBeforeKey = 1, kOnKey = 2 };
    constexpr float kHermiteScale = 0.00390625f;   // 1/256: tangents are per frame, times in 1/256 frames

    const Model record(model);
    const bool byte_times = record.animation_length() <= kShortAnimation;
    const int32_t channels = static_cast<int8_t>(mode) == kRootOnly ? kRootChannels : kAllChannels;
    const uint32_t header = record.animation();
    uint32_t counts = load<uint32_t>(header);
    uint32_t times = load<uint32_t>(header + 4);
    uint32_t values = load<uint32_t>(header + 8);
    uint32_t types = header + 12;
    const auto end_time = [record] { return static_cast<uint32_t>(record.animation_length()) << 8; };

    for (int32_t channel = 0; channel < channels; ++channel, ++types, out += 4) {
        if (load<uint8_t>(types) < 1) {
            store<float>(out, 0.0f);
            continue;
        }
        if (load<uint8_t>(types) == kConstant) {
            store<uint32_t>(out, load<uint32_t>(values));   // a bit copy
            values += 4;
            continue;
        }

        // Find the first key at or after `time`.
        uint8_t where = kBetweenKeys;
        uint32_t previous = kFirstKeyTime;
        uint32_t key = 0;
        uint32_t next = end_time();
        const uint32_t count = load<uint8_t>(counts++);
        if (count != 0 && static_cast<int32_t>(count) > 0) {
            do {
                next = (byte_times ? load<uint8_t>(times + (key & 0xFFFF))
                                   : load<uint16_t>(times + 2 * (key & 0xFFFF)))
                       << 8;
                if (next == time) {
                    where = kOnKey;
                    break;
                }
                if (time < next) {
                    where = kBeforeKey;
                    break;
                }
                ++key;
                previous = next;
            } while (static_cast<int32_t>(key & 0xFFFF) < static_cast<int32_t>(count));
        }
        times += byte_times ? count : 2 * count;

        const bool linear = load<uint8_t>(types) == kLinear;
        if (where == kOnKey) {
            ++key;
            if (linear) {
                store<uint32_t>(out, load<uint32_t>(values + 4 * (key & 0xFFFF) + 4));
                values += 4 * (count + 2);
            } else {
                store<uint32_t>(out, load<uint32_t>(values + 12 * (key & 0xFFFF)));
                values += 4 * (3 * count + 4);
            }
            continue;
        }

        if (where == kBetweenKeys) next = end_time();
        const uint32_t span = next - previous, elapsed = time - previous;
        const float span_signed = static_cast<float>(static_cast<int32_t>(span));
        if (linear) {
            const float length = 0.0f > span_signed ? span_signed + kTwoPow32 : span_signed;
            const float u = unsigned_to_float(elapsed) / length;
            const uint32_t pair = values + 4 * (key & 0xFFFF);
            const float from = load<float>(pair);
            const float delta = load<float>(pair + 4) - from;
            store<float>(out, u * delta + from);
            values += 4 * (count + 2);
            continue;
        }

        // Cubic Hermite between key value v0 (tangents a, b) and the next key's value v1.
        const float length = 0.0f > span_signed ? span_signed + kTwoPow32 : span_signed;
        float elapsed_float = static_cast<float>(static_cast<int32_t>(elapsed));
        if (static_cast<int32_t>(elapsed) < 0) elapsed_float = elapsed_float + kTwoPow32;
        const float u = elapsed_float / length;
        const uint32_t triple = values + 12 * (key & 0xFFFF);
        const float v0 = load<float>(triple), a = load<float>(triple + 4), b = load<float>(triple + 8);
        const float v1 = load<float>(triple + 12);
        const float two = 1.0f + 1.0f;
        const float u2 = u * u;
        const float u3 = u * u2;
        const float three_u2 = u2 * 3.0f;
        const float two_u3 = u3 * two;
        const float h00 = (two_u3 - three_u2) + 1.0f;
        const float h01 = three_u2 - two_u3;
        const float position = v0 * h00 + h01 * v1;
        const float h10 = (u - u2 * two) + u3;
        const float h11 = u3 - u2;
        const float slope = ((a * h10 + h11 * b) * length) * kHermiteScale;
        store<float>(out, position + slope);
        values += 4 * (3 * count + 4);
    }

    if (static_cast<int8_t>(mode) == kRootOnly) return;
    constexpr float kHalfTurn = 32768.0f;
    constexpr uint32_t kOffsetChannels[] = {4, 64, 100, 68, 104, 140, 164, 60, 96, 132, 156};
    constexpr uint32_t kNegatedChannels[] = {64, 100, 0, 132, 156};
    const uint32_t pose = record.pose();
    for (uint32_t offset : kOffsetChannels) store<float>(pose + offset, load<float>(pose + offset) + kHalfTurn);
    for (uint32_t offset : kNegatedChannels) store<float>(pose + offset, -load<float>(pose + offset));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0A8876, anim_evaluate_pose, game::gfx::anim_evaluate_pose)
