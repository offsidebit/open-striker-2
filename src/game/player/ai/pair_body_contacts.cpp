// Body-part contacts of the pair that the point-to-point player separation leaves out (the two players at +8/+12
// of the pair record, slots +0/+4). When the two are close, their bodies are compared as bounding spheres in two
// levels: five body groups, each with a representative part and a radius, and inside every group pair that
// touches, each part against each part with the part radii. Every touching part pair is recorded in the pair
// record (masks and headings) for ai_pair_push_apart_midpoints, which then pushes those parts apart.
//
// The part positions come from ai_pair_midpoint3(player, part, &x, &y, &z), which writes into the frame's locals.
// The inner loops overwrite the first player's point that the group test computed, and the next group pair is
// tested against whatever part point was written last - the original reads the locals, so this does too.
#include <cmath>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairMidpoint3 = 0x0C07BCC0;          // ai_pair_midpoint3(player, part, &x, &y, &z (stack))
constexpr uint32_t kPrepareContacts = 0x0C07B0AA;        // ai_pair_prepare_heading_distances(pair)
constexpr uint32_t kScanTeamRows = 0x0C07B71E;           // ai_pair_scan_team_rows(pair)
constexpr uint32_t kSeparationStep = 0x0C07AB38;         // the separation proper (sub_0c07ab38(pair))

// Body tables: five groups, and the parts 0..16.
constexpr uint32_t kGroupRadius = 0x0C1928B0;    // float[5]; group 0's radius is also the pair's near distance
constexpr uint32_t kGroupPart = 0x0C1928D8;      // s32[5]: the part that stands for the group
constexpr uint32_t kGroupFirstPart = 0x0C1928EC; // s32[5]
constexpr uint32_t kGroupLastPart = 0x0C192900;  // s32[5], inclusive
constexpr uint32_t kPartRadius = 0x0C192914;     // float per part
constexpr int32_t kGroupCount = 5;

// The pair record.
constexpr uint32_t kPairSlotA = 0, kPairSlotB = 4;        // words: the player slots of the pair
constexpr uint32_t kPairPlayerA = 8, kPairPlayerB = 12;   // the two player records
constexpr uint32_t kPairPartsA = 40, kPairPartsB = 44;    // words: bit per part of A / of B that touches
constexpr uint32_t kPairPartsOfA = 48;      // word per part of A: bits of the parts of B it touches
constexpr uint32_t kPairPartsOfB = 116;     // word per part of B: bits of the parts of A it touches
constexpr uint32_t kPairHeadingOfA = 184;   // word per part of A: B's heading (u16)
constexpr uint32_t kPairHeadingOfB = 252;   // word per part of B: A's heading (u16)
constexpr uint32_t kPairMasks = 320;        // word per slot: bit per slot it may collide with

// Player record: position x/z and a second point x/z (by its use the previous position).
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerPreviousX = 1148, kPlayerPreviousZ = 1156;

constexpr float kTinySquare = 0x1.ad7f28p-24f;   // 9.99999941e-08 (0x33D6BF94)

// Frame: r8..r13, fr14, fr15 and pr pushed (36 bytes) and 76 bytes of locals; the part points are locals.
constexpr uint32_t kFrameBytes = 36 + 76;
constexpr uint32_t kPointB = 0;     // x, y, z of the second player's part
constexpr uint32_t kPointA = 12;    // x, y, z of the first player's part

// `mask |= 1 << bit` with the original's arithmetic shift (shad).
void set_bit(uint32_t word, uint32_t bit) { store<uint32_t>(word, load<uint32_t>(word) | op_shad(1, bit)); }

// The direction of the player's last step: from its previous point to its position.
uint32_t step_heading(ContextPointer context, uint32_t player) {
    const float dz = load<float>(player + kPlayerZ) - load<float>(player + kPlayerPreviousZ);
    const float dx = load<float>(player + kPlayerX) - load<float>(player + kPlayerPreviousX);
    return static_cast<uint32_t>(static_cast<int16_t>(context_angle(context, dx, dz)));
}

// Distance between the two part points in the locals (dot product of the difference, w = 0).
float points_apart(const GuestFrame& frame) {
    using gfx::vector_unit::Vec4;
    const Vec4 d{load<float>(frame[kPointA]) - load<float>(frame[kPointB]),
                 load<float>(frame[kPointA + 4]) - load<float>(frame[kPointB + 4]),
                 load<float>(frame[kPointA + 8]) - load<float>(frame[kPointB + 8]), 0.0f};
    return std::sqrt(gfx::vector_unit::dot(d, d));
}

}  // namespace

// ai_pair_prepare_heading_distances(pair).
void pair_prepare_heading_distances(uint32_t pair, ContextPointer context) {
    const uint32_t first = load<uint32_t>(pair + kPairPlayerA);
    const uint32_t second = load<uint32_t>(pair + kPairPlayerB);
    if (load<uint32_t>(first) == 0 || load<uint32_t>(second) == 0) return;
    GuestFrame frame(kFrameBytes);

    const float apartZ = load<float>(first + kPlayerZ) - load<float>(second + kPlayerZ);
    const float apartX = load<float>(first + kPlayerX) - load<float>(second + kPlayerX);
    const float squared = apartZ * apartZ + apartX * apartX;
    const float distance = kTinySquare > squared ? 0.0f : std::sqrt(squared);
    if (distance > load<float>(kGroupRadius)) return;

    const uint32_t headingA = step_heading(context, first);
    const uint32_t headingB = step_heading(context, second);

    // ai_pair_midpoint3 of `player`'s `part` into the point at `point` (z pushed as its fifth argument).
    const auto part_point = [&](uint32_t player, uint32_t part, uint32_t point) {
        PushedWords pushed{frame[point + 8]};
        return call_game<int32_t>(kPairMidpoint3, player, part, frame[point], frame[point + 4]) != 0;
    };

    for (int32_t groupA = 0; groupA < kGroupCount; ++groupA) {
        if (!part_point(first, load<uint32_t>(kGroupPart + 4 * groupA), kPointA)) continue;
        const float radiusA = load<float>(kGroupRadius + 4 * groupA);
        for (int32_t groupB = 0; groupB < kGroupCount; ++groupB) {
            if (!part_point(second, load<uint32_t>(kGroupPart + 4 * groupB), kPointB)) continue;
            if (points_apart(frame) > load<float>(kGroupRadius + 4 * groupB) + radiusA) continue;

            for (int32_t partA = load<int32_t>(kGroupFirstPart + 4 * groupA);
                 !(partA > load<int32_t>(kGroupLastPart + 4 * groupA)); ++partA) {
                if (!part_point(first, partA, kPointA)) continue;
                const float partRadiusA = load<float>(kPartRadius + 4 * partA);
                for (int32_t partB = load<int32_t>(kGroupFirstPart + 4 * groupB);
                     !(partB > load<int32_t>(kGroupLastPart + 4 * groupB)); ++partB) {
                    if (!part_point(second, partB, kPointB)) continue;
                    const float apart = points_apart(frame);
                    if (!(load<float>(kPartRadius + 4 * partB) + partRadiusA > apart)) continue;

                    // The slots may collide; the parts touch. Each slot word is re-read, as in the original.
                    const auto slot = [&](uint32_t field) { return load<uint32_t>(pair + field); };
                    set_bit(pair + kPairMasks + 4 * slot(kPairSlotA), slot(kPairSlotB));
                    set_bit(pair + kPairMasks + 4 * slot(kPairSlotB), slot(kPairSlotA));
                    set_bit(pair + kPairPartsA, partA);
                    set_bit(pair + kPairPartsB, partB);
                    set_bit(pair + kPairPartsOfA + 4 * partA, partB);
                    set_bit(pair + kPairPartsOfB + 4 * partB, partA);
                    store<uint32_t>(pair + kPairHeadingOfA + 4 * partA, headingB & 0xFFFF);
                    store<uint32_t>(pair + kPairHeadingOfB + 4 * partB, headingA & 0xFFFF);
                }
            }
        }
    }
}

// ai_pair_step_a_separation_scan(pair): the body-part contacts of the excluded pair, the scan of all player pairs,
// then the separation itself (a tail jump: it returns to this function's caller).
void pair_step_a_separation_scan(uint32_t pair) {
    constexpr uint32_t kSavedBytes = 8;   // r13, pr
    {
        GuestFrame frame(kSavedBytes);
        call_game(kPrepareContacts, pair);
        call_game(kScanTeamRows, pair);
    }
    tail_call_game(kSeparationStep, pair);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07B0AA, ai_pair_prepare_heading_distances, game::player::pair_prepare_heading_distances)
VS2_GAME_FUNCTION(0x0C07A904, ai_pair_step_a_separation_scan, game::player::pair_step_a_separation_scan)
