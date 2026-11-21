// Scan of every pair of active players against a pair record: players i and j (both with a descriptor and the in-play
// flag, bit 14 of the word at +24) whose positions are closer than 0.6 (0.36 squared) and whose pair midpoints
// exist get each other's bit set in the neighbour masks (words at +320 + 4 * index of the pair record) and the
// heading from i to j (and the opposite one for j) in the words from +408. The context (r14) is the match context:
// +196 holds the player objects and its first word the heading function (atan2 of dx, dz).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {

using gfx::vector_unit::planar_length_squared;
namespace {

constexpr uint32_t kPairMidpoint3 = 0x0C07BCC0;      // ai_pair_midpoint3(player, row, &x, &y, &z (stack))

constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kPlayerCount = 22;

constexpr uint32_t kPlayerFlags = 24;                // word: bit 14 = in play
constexpr uint32_t kFlagInPlayShift = 14;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144; // floats

constexpr uint32_t kPairMasks = 320, kPairHeadings = 408;   // a word per player index
constexpr uint32_t kHalfTurn = 0x8000;
constexpr float kNearSquared = 0x1.70a3d4p-2f;       // 0.36

constexpr uint32_t kFrameBytes = 32 + 28;            // registers and return address the original pushed, plus locals
// The two midpoints are written into these locals: x, y and z of the first player, then of the second.
constexpr uint32_t kFirstX = 8, kFirstY = 24, kFirstZ = 12;
constexpr uint32_t kSecondX = 0, kSecondY = 20, kSecondZ = 4;

bool in_play(uint32_t player) {
    return load<uint32_t>(player) != 0 && ((load<uint32_t>(player + kPlayerFlags) >> kFlagInPlayShift) & 1) != 0;
}

}  // namespace

void pair_scan_team_rows(uint32_t pair, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const auto player_at = [&](uint32_t index) {
        return load<uint32_t>(context.address + kContextPlayers + 4 * index);
    };

    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const uint32_t first = player_at(i);
        if (!in_play(first)) continue;
        for (uint32_t j = i; j < kPlayerCount; ++j) {
            if (j == i) continue;
            const uint32_t second = player_at(j);
            if (!in_play(second)) continue;

            // Squared distance, summed as the original's dot product.
            const float apartZ = load<float>(first + kPlayerZ) - load<float>(second + kPlayerZ);
            const float apartX = load<float>(first + kPlayerX) - load<float>(second + kPlayerX);
            if (!(kNearSquared > planar_length_squared(apartZ, apartX))) continue;

            {
                PushedWords pushed{frame[kFirstZ]};
                if (call_game<int32_t>(kPairMidpoint3, first, 0u, frame[kFirstX], frame[kFirstY]) == 0) continue;
            }
            {
                PushedWords pushed{frame[kSecondZ]};
                if (call_game<int32_t>(kPairMidpoint3, second, 0u, frame[kSecondX], frame[kSecondY]) == 0) continue;
            }

            const float dx = load<float>(frame[kFirstX]) - load<float>(frame[kSecondX]);
            const float dz = load<float>(frame[kFirstZ]) - load<float>(frame[kSecondZ]);
            const uint32_t heading = static_cast<uint16_t>(context_angle(context.address, dx, dz));

            const uint32_t firstMask = pair + kPairMasks + 4 * i;
            store<uint32_t>(firstMask, load<uint32_t>(firstMask) | (1u << j));
            store<uint32_t>(pair + kPairHeadings + 4 * i, heading);
            const uint32_t secondMask = pair + kPairMasks + 4 * j;
            store<uint32_t>(secondMask, load<uint32_t>(secondMask) | (1u << i));
            store<uint32_t>(pair + kPairHeadings + 4 * j, (heading + kHalfTurn) & 0xFFFF);
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07B71E, ai_pair_scan_team_rows, game::player::pair_scan_team_rows)
