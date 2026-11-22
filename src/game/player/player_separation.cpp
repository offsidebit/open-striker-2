// Separation of overlapping players. A pair table record (`pairs`) keeps, for each of the 22 player slots, a
// bitmask of the slots it may collide with (+320), a skip byte (+16), a heading per slot (+408) and a "pushed this
// frame" word per slot (+1040). Its first two words name one pair that the point-to-point separation leaves out;
// that pair (whose players are at +8 and +12) is separated body part by body part instead.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kSlotCount = 22;
constexpr uint32_t kPairExcludedA = 0;    // word: slot index of the excluded pair
constexpr uint32_t kPairExcludedB = 4;    // word: the other slot of the excluded pair
constexpr uint32_t kPairSkip = 16;        // bytes per slot: non-zero skips the slot
constexpr uint32_t kPairMasks = 320;      // words per slot: bit j set when slot j may collide with it
constexpr uint32_t kPairHeadings = 408;   // words per slot: binary angle the slot is pushed along
constexpr uint32_t kPairPushed = 1040;    // words per slot: set to 1 when the slot took part in a separation

constexpr uint32_t kContextAnchors = 84;  // in the context (r14): words per anchor index; +36 non-zero = anchored
constexpr uint32_t kAnchorFixed = 36;
constexpr uint32_t kContextPlayers = 196; // in the context: player records per slot

// Player record.
constexpr uint32_t kPlayerPresent = 0x00;   // word: zero for an empty slot
constexpr uint32_t kPlayerSideLocked = 13;  // signed byte: non-zero exempts the player from anchoring
constexpr uint32_t kPlayerAnchor = 14;      // signed byte: index into the context's anchor table
constexpr uint32_t kPlayerFlags = 24;       // word: bit 14 marks a player that takes part in collisions
constexpr uint32_t kPlayerX = 1136;         // float
constexpr uint32_t kPlayerZ = 1144;         // float
constexpr uint32_t kPlayerWeight = 1168;    // float: share of the push is weight / (weight + other weight)
constexpr uint32_t kCollidesBit = 14;

constexpr uint32_t kShiftPosition = 0x0C0DADE4;  // player_shift_position(player, dx, dz)
constexpr uint32_t kPairMidpoint3 = 0x0C07BCC0;  // ai_pair_midpoint3(player, part, &x, &y, &z (stack)) -> 0 if none

constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

// Length of (dx, dz) as the game takes it: zero when the square is tiny, so no square root of (almost) nothing.
float planar_distance(float dx, float dz) {
    const float square = dz * dz + dx * dx;
    return kTinySquare > square ? 0.0f : std::sqrt(square);
}

bool collides(uint32_t player) {
    if (load<uint32_t>(player + kPlayerPresent) == 0) return false;
    return ((load<uint32_t>(player + kPlayerFlags) >> kCollidesBit) & 1) != 0;
}

// Whether the player is held in place: not side-locked and its anchor entry is fixed.
bool anchored(uint32_t player, uint32_t context) {
    if (load<int8_t>(player + kPlayerSideLocked) != 0) return false;
    const int32_t anchor = load<int8_t>(player + kPlayerAnchor);
    return load<uint32_t>(load<uint32_t>(context + kContextAnchors + 4 * anchor) + kAnchorFixed) != 0;
}

// Moves the player by `amount` along the binary angle `heading` (sine on x, cosine on z).
void push(uint32_t player, uint32_t heading, float amount) {
    const math::SineCosine direction = math::fsca_sin_cos(heading);
    const float dx = direction.sin * amount;
    const float dz = direction.cos * amount;
    call_game<void>(kShiftPosition, player, dx, dz);
}

}  // namespace

// player_separate_overlapping: for every pair of colliding slots (i < j, j in i's mask, not the excluded pair) closer than 0.6,
// pushes them apart by the overlap. An anchored player stays put and the other one takes the whole push along its
// heading turned by 2048; otherwise the push is split by weight (at least a fifth for the first player), each along
// its own heading. Both slots are marked as pushed.
void separate_players(uint32_t pairs, ContextPointer context) {
    constexpr float kContactDistance = 0x1.333332p-1f;  // game value 0.599999964 (0x3F199999)
    constexpr float kMinShare = 0x1.999998p-3f;         // game value 0.199999988 (0x3E4CCCCC)
    constexpr float kTinyWeight = 0x1.0624dcp-10f;      // game value 0.000999999931 (0x3A83126E)
    constexpr uint32_t kTurnAway = 2048;
    const uint32_t ctx = context.address;

    GuestFrame frame(76);  // ten saved registers (four floats), the return address and 32 bytes of locals
    for (int32_t i = 0; i < kSlotCount; ++i) {
        if (load<uint32_t>(pairs + kPairMasks + 4 * i) == 0) continue;
        if (load<int8_t>(pairs + kPairSkip + i) != 0) continue;
        const uint32_t first = load<uint32_t>(ctx + kContextPlayers + 4 * i);
        if (!collides(first)) continue;
        for (int32_t j = i; j < kSlotCount; ++j) {
            if (j == i) continue;
            const uint32_t second = load<uint32_t>(ctx + kContextPlayers + 4 * j);
            if (!collides(second)) continue;
            if (((1u << j) & load<uint32_t>(pairs + kPairMasks + 4 * i)) == 0) continue;
            const uint32_t excludedA = load<uint32_t>(pairs + kPairExcludedA);
            if (static_cast<uint32_t>(i) == excludedA &&
                static_cast<uint32_t>(j) == load<uint32_t>(pairs + kPairExcludedB)) {
                continue;
            }
            if (static_cast<uint32_t>(i) == load<uint32_t>(pairs + kPairExcludedB) &&
                static_cast<uint32_t>(j) == excludedA) {
                continue;
            }

            const float dx = load<float>(first + kPlayerX) - load<float>(second + kPlayerX);
            const float dz = load<float>(first + kPlayerZ) - load<float>(second + kPlayerZ);
            const float distance = planar_distance(dx, dz);
            const float overlap = -distance + kContactDistance;
            if (0.0f > overlap) continue;

            int32_t fixed = 0;
            if (anchored(first, ctx)) fixed = 1;
            if (anchored(second, ctx)) fixed = 2;
            if (fixed == 1) {
                push(second, load<uint32_t>(pairs + kPairHeadings + 4 * j) + kTurnAway, overlap);
            } else if (fixed == 2) {
                push(first, load<uint32_t>(pairs + kPairHeadings + 4 * i) + kTurnAway, overlap);
            } else {
                float total = load<float>(first + kPlayerWeight) + load<float>(second + kPlayerWeight);
                if (total == 0.0f) total = kTinyWeight;
                float share = load<float>(first + kPlayerWeight) / total;
                if (kMinShare > share) share = kMinShare;
                const float firstPush = overlap * share;
                push(first, load<uint32_t>(pairs + kPairHeadings + 4 * i), firstPush);
                push(second, load<uint32_t>(pairs + kPairHeadings + 4 * j), overlap - firstPush);
            }
            store<uint32_t>(pairs + kPairPushed + 4 * i, 1);
            store<uint32_t>(pairs + kPairPushed + 4 * j, 1);
        }
    }
}

// ai_pair_push_apart_midpoints: separation of the pair the point-to-point pass leaves out (slots a and b, the record's
// first two words). When b is in a's collision mask, the first combination of a body part i of a and a part j of b
// (three parts each, j in the mask word +48 + 4 * i) whose midpoints both exist is pushed apart until the two parts
// just touch, i.e. by the sum of their radii minus their distance. A slot whose skip byte is set stays put and the
// other one takes the whole push; otherwise the contact point divides the segment between them in the ratio of the
// radii and each player moves out of it by its own radius minus its distance to it. Only that one combination is
// handled per call; the moved slots are marked as pushed.
void push_apart_part_midpoints(uint32_t pairs, ContextPointer context) {
    constexpr uint32_t kPairPlayerA = 8, kPairPlayerB = 12;  // player records of slots a and b
    constexpr uint32_t kPartMasks = 48;      // words per part of a: bit j set when it may touch part j of b
    constexpr uint32_t kPartRadii = 0x0C192914;  // floats per body part
    constexpr int32_t kPartCount = 3;
    constexpr uint32_t kHalfTurn = 0x8000;

    // Ten saved registers (four floats), the return address and 64 bytes of locals; the midpoints land in these.
    GuestFrame frame(6 * 4 + 4 * 4 + 4 + 64);
    constexpr uint32_t kAx = 0, kAy = 60, kAz = 4;
    constexpr uint32_t kBx = 8, kBy = 56, kBz = 12;
    const auto midpoint = [&](uint32_t player, int32_t part, uint32_t x, uint32_t y, uint32_t z) {
        PushedWords pushed{frame[z]};
        return call_game<int32_t>(kPairMidpoint3, player, static_cast<uint32_t>(part), frame[x], frame[y]) != 0;
    };

    const uint32_t slotA = load<uint32_t>(pairs + kPairExcludedA);
    const uint32_t slotB = load<uint32_t>(pairs + kPairExcludedB);
    if ((op_shad(1, slotB) & load<uint32_t>(pairs + kPairMasks + 4 * slotA)) == 0) return;
    const uint32_t playerA = load<uint32_t>(pairs + kPairPlayerA);
    const uint32_t playerB = load<uint32_t>(pairs + kPairPlayerB);

    for (int32_t i = 0; i < kPartCount; ++i) {
        for (int32_t j = 0; j < kPartCount; ++j) {
            if ((load<uint32_t>(pairs + kPartMasks + 4 * i) & (1u << j)) == 0) continue;
            if (!midpoint(playerA, i, kAx, kAy, kAz)) continue;
            if (!midpoint(playerB, j, kBx, kBy, kBz)) continue;

            const float ax = load<float>(frame[kAx]), az = load<float>(frame[kAz]);
            const float bx = load<float>(frame[kBx]), bz = load<float>(frame[kBz]);
            const float radiusA = load<float>(kPartRadii + 4 * i);
            const float radiusB = load<float>(kPartRadii + 4 * j);

            if (load<int8_t>(pairs + kPairSkip + slotA) != 0) {
                const float distance = planar_distance(ax - bx, az - bz);
                const uint32_t heading = static_cast<uint16_t>(context_angle(context, bx - ax, bz - az));
                push(playerB, heading, (radiusA + radiusB) - distance);
                store<uint32_t>(pairs + kPairPushed + 4 * slotB, 1);
            } else if (load<int8_t>(pairs + kPairSkip + slotB) != 0) {
                const float distance = planar_distance(bx - ax, bz - az);
                const uint32_t heading = static_cast<uint16_t>(context_angle(context, ax - bx, az - bz));
                push(playerA, heading, (radiusA + radiusB) - distance);
                store<uint32_t>(pairs + kPairPushed + 4 * slotA, 1);
            } else {
                const float ratio = radiusA / (radiusA + radiusB);
                const float contactZ = ratio * (bz - az) + az;
                const float contactX = ratio * (bx - ax) + ax;
                const float pushA = radiusA - planar_distance(contactX - ax, contactZ - az);
                const uint32_t heading = static_cast<uint16_t>(context_angle(context, ax - bx, az - bz));
                push(playerA, heading, pushA);
                const float pushB = radiusB - planar_distance(contactX - bx, contactZ - bz);
                push(playerB, heading + kHalfTurn, pushB);
                store<uint32_t>(pairs + kPairPushed + 4 * slotA, 1);
                store<uint32_t>(pairs + kPairPushed + 4 * slotB, 1);
            }
            return;
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07B88C, player_separate_overlapping, game::player::separate_players)
VS2_GAME_FUNCTION(0x0C07B3CC, ai_pair_push_apart_midpoints, game::player::push_apart_part_midpoints)
