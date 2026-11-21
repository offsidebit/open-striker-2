// Separation of overlapping players. A pair table record (`pairs`) keeps, for each of the 22 player slots, a
// bitmask of the slots it may collide with (+320), a skip byte (+16), a heading per slot (+408) and a "pushed this
// frame" word per slot (+1040). Its first two words name one pair that is never separated.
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

// sub_0c07b88c: for every pair of colliding slots (i < j, j in i's mask, not the excluded pair) closer than 0.6,
// pushes them apart by the overlap. An anchored player stays put and the other one takes the whole push along its
// heading turned by 2048; otherwise the push is split by weight (at least a fifth for the first player), each along
// its own heading. Both slots are marked as pushed.
void separate_players(uint32_t pairs, ContextPointer context) {
    constexpr float kContactDistance = 0x1.333332p-1f;  // game value 0.599999964 (0x3F199999)
    constexpr float kMinShare = 0x1.999998p-3f;         // game value 0.199999988 (0x3E4CCCCC)
    constexpr float kTinySquare = 0x1.ad7f28p-24f;      // game value 9.99999941e-08 (0x33D6BF94)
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
            const float dzSquare = dz * dz;
            const float square = dx * dx + dzSquare;
            const float distance = kTinySquare > square ? 0.0f : std::sqrt(square);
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

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07B88C, player_separate_overlapping, game::player::separate_players)
