// Which of the active 176-byte records of the table at 0C1AC6B4 (one per bit of the mask word at 0C18A78C) reach
// a sphere. Hand-written vector code (fipr, fsqrt); the floats are computed in the original's order with the
// emulated instructions' semantics so the comparisons come out the same.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"

namespace vs2::game::gfx {
namespace {

using vector_unit::dot;
using vector_unit::Vec4;

constexpr uint32_t kActiveMask = 0x0C18A78C;   // word: bit i set when record i is active
constexpr uint32_t kRecords = 0x0C1AC6B4;
constexpr uint32_t kRecordBytes = 176;

// Record fields.
constexpr uint32_t kKind = 2;                       // s16: 2 always reaches, 3 by distance, 4 by distance and cone
constexpr uint32_t kPosition = 116;                 // 3 floats
constexpr uint32_t kRange = 160;                    // float
constexpr uint32_t kDirection = 128;                // 3 floats
constexpr uint32_t kConeCosine = 88;                // float
constexpr uint32_t kConeSine = 164;                 // float
constexpr int32_t kKindAlways = 2, kKindPoint = 3, kKindCone = 4;

// fneg: the sign bit flipped (also for a NaN).
float negate(float value) {
    const uint32_t bits = float_bits(value) ^ 0x80000000u;
    float result;
    std::memcpy(&result, &bits, sizeof result);
    return result;
}

// Whether record `record` reaches the sphere (`centre`, `radius`). Kinds other than 2, 3 and 4 never do.
bool record_reaches(uint32_t record, const float centre[3], float radius) {
    const int32_t kind = load<int16_t>(record + kKind);
    if (kind == kKindAlways) return true;
    if (kind != kKindPoint && kind != kKindCone) return false;

    const Vec4 offset{load<float>(record + kPosition) - centre[0], load<float>(record + kPosition + 4) - centre[1],
                      load<float>(record + kPosition + 8) - centre[2], 0.0f};
    const float limit = load<float>(record + kRange) + radius;
    const float distance = std::sqrt(dot(offset, offset));
    if (distance > limit) return false;
    if (kind == kKindPoint) return true;

    if (radius > distance) return true;   // the sphere contains the record's position
    float inverse = 1.0f;
    inverse /= distance;
    const Vec4 direction{load<float>(record + kDirection), load<float>(record + kDirection + 4),
                         load<float>(record + kDirection + 8), 0.0f};
    // fipr fv0,fv2 with fr3 = distance - distance (0, or NaN for an infinite distance) and fr11 = 0.
    const Vec4 lever{offset.x, offset.y, offset.z, distance - distance};
    float along = negate(dot(lever, direction));
    if (lever.w > along) return false;
    along *= inverse;
    const float coneCosine = load<float>(record + kConeCosine);
    if (coneCosine > along) return true;
    float coneSine = load<float>(record + kConeSine);
    float ratio = inverse * radius;   // fmul fr7,fr13
    coneSine *= ratio;
    ratio *= ratio;
    float widened = 1.0f;
    widened -= ratio;
    widened = std::sqrt(widened);
    const float edge = coneCosine * widened - coneSine;
    return !(edge > along);
}

}  // namespace

// engine_loop_state_prologue @0C0494A0: `sphere` holds four floats, a centre and a radius. Returns a mask with bit
// i set for every active record i (bit i of the word at 0C18A78C) that reaches the sphere: kind 2 always; kind 3
// when the distance between the centres is within the record's range (+160) plus the radius; kind 4 when that
// holds and the sphere also overlaps the record's cone (direction +128, cosine +88, sine +164). The scan stops
// after the highest active bit.
uint32_t light_sphere_mask(uint32_t sphere) {
    const float centre[3] = {load<float>(sphere), load<float>(sphere + 4), load<float>(sphere + 8)};
    const float radius = load<float>(sphere + 12);
    uint32_t remaining = load<uint32_t>(kActiveMask);
    uint32_t result = 0;
    uint32_t record = kRecords;
    for (uint32_t bit = 1;; bit <<= 1, record += kRecordBytes) {
        const bool active = (remaining & 1) != 0;
        remaining >>= 1;
        if (active && record_reaches(record, centre, radius)) result |= bit;
        if (remaining == 0) return result;
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0494A0, engine_loop_state_prologue, game::gfx::light_sphere_mask)
