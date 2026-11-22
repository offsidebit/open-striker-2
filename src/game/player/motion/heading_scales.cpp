// Six float fields of a record derived from a base record, scaled by factors that depend on the heading angle.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {

// player_scale_by_heading @0C0B3BC2: reads the heading angle (word +148, taken as an absolute value, low 15 bits) and its
// cosine c. The factors are a = 1 + 0.2 * |c| and b = 1 + 0.2 * (1 - |c|). The base record (word +136) supplies
// six floats which are scaled and stored in the record itself: +88 -> +196, +76 -> +184, +72 -> +180, +68 -> +176
// (all times a), +80 -> +188, +84 -> +192 (times b). The original leaves a stray value in its result register.
void scale_by_heading(uint32_t record) {
    constexpr uint32_t kHeading = 148;
    constexpr uint32_t kBase = 136;
    constexpr uint32_t kAngleMask = 0x7FFF;
    constexpr float kOne = 1.0f;
    constexpr float kWeight = 0x1.999998p-3f;  // game value 0.199999988 (0x3E4CCCCC)
    struct Scale {
        uint32_t from, to;
        bool along;  // scaled by the factor of |cos| rather than the one of 1 - |cos|
    };
    constexpr Scale kScales[] = {{88, 196, true}, {76, 184, true}, {72, 180, true},
                                 {68, 176, true}, {80, 188, false}, {84, 192, false}};

    const int32_t heading = load<int32_t>(record + kHeading);
    const uint32_t angle = (heading >= 0 ? static_cast<uint32_t>(heading) : -static_cast<uint32_t>(heading)) &
                           0xFFFF & kAngleMask;
    const float cosine = std::fabs(math::fsca_sin_cos(angle).cos);
    const float complement = kOne - cosine;
    const float along = kWeight * cosine + kOne;
    const float across = kWeight * complement + kOne;
    for (const Scale& scale : kScales) {
        const float factor = scale.along ? along : across;
        store<float>(record + scale.to, load<float>(load<uint32_t>(record + kBase) + scale.from) * factor);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B3BC2, player_scale_by_heading, game::player::scale_by_heading)
