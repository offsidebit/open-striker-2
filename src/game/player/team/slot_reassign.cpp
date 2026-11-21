// Re-assignment of a short list of player slots to the nearest free team members.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kMaxEntries = 5;  // the original's frame holds five entries per array; callers pass at most 5
constexpr int32_t kNoSlot = -2;

// Fields of a player's owner record (+0xD00 of the player record) that travel with a slot.
constexpr uint32_t kPlayerOwner = 0xD00;
constexpr uint32_t kOwnerBlocked = 15;  // s8: 1 = this player cannot keep or take a slot
constexpr uint32_t kOwnerPointA = 456, kOwnerPointB = 460;  // floats, moved along with the slot
constexpr uint32_t kOwnerX = 464, kOwnerZ = 468;            // floats: the slot's position

// Team record: the range of player indices (words, inclusive) that may take a slot.
constexpr uint32_t kTeamFirst = 8, kTeamLast = 44;

constexpr uint32_t kCtxPlayers = 196;  // MatchContext::player array

uint32_t owner_of(ContextPointer context, uint32_t index) {
    const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * index);
    return load<uint32_t>(player + kPlayerOwner);
}

}  // namespace

// `slots` holds `count` player indices of the team `side`. Each entry whose player is blocked (+15 == 1), or whose
// index was already taken by an earlier entry, is given the nearest team member (indices team+8 .. team+44) that is
// neither blocked nor taken, measured from the entry's position (+464/+468; distance 0 below 1e-7 squared, nothing
// farther than 500); with no candidate it becomes -2. Afterwards the indices are written back and the four position
// floats of each entry are stored into the owner record of the player now holding it.
void reassign_blocked_slots(uint32_t /*unused*/, int32_t side, int32_t count, uint32_t slots,
                            ContextPointer context) {
    const MatchContext ctx(context);
    const float kMinSquared = float_from_bits(0x33D6BF94);  // 9.9999994e-8
    constexpr float kFarthest = 500.0f;

    int32_t slot[kMaxEntries], taken[kMaxEntries];
    uint32_t owner[kMaxEntries];
    float x[kMaxEntries], z[kMaxEntries], pointA[kMaxEntries], pointB[kMaxEntries];
    const uint32_t team = ctx.team(side);
    for (int32_t i = 0; i < count; ++i) {
        slot[i] = static_cast<int32_t>(load<uint32_t>(slots + 4 * static_cast<uint32_t>(i)));
        owner[i] = owner_of(context, static_cast<uint32_t>(slot[i]));
        x[i] = load<float>(owner[i] + kOwnerX);
        z[i] = load<float>(owner[i] + kOwnerZ);
        pointA[i] = load<float>(owner[i] + kOwnerPointA);
        pointB[i] = load<float>(owner[i] + kOwnerPointB);
        taken[i] = kNoSlot;
    }

    const auto is_taken = [&](int32_t index) {
        bool found = false;
        for (int32_t j = 0; j < count; ++j) {
            if (taken[j] == index) found = true;
        }
        return found;
    };
    for (int32_t i = 0; i < count; ++i) {
        const bool duplicate = is_taken(slot[i]);
        if (load<int8_t>(owner[i] + kOwnerBlocked) == 1 || duplicate) {
            int32_t best = kNoSlot;
            float bestDistance = kFarthest;
            for (int32_t candidate = static_cast<int32_t>(load<uint32_t>(team + kTeamFirst));
                 candidate <= static_cast<int32_t>(load<uint32_t>(team + kTeamLast)); ++candidate) {
                const uint32_t other = owner_of(context, static_cast<uint32_t>(candidate));
                const float dx = x[i] - load<float>(other + kOwnerX);
                const float dz = z[i] - load<float>(other + kOwnerZ);
                const float squared = dx * dx + dz * dz;
                const float distance = kMinSquared > squared ? 0.0f : std::sqrt(squared);
                const bool candidateTaken = is_taken(candidate);
                if (load<int8_t>(other + kOwnerBlocked) != 1 && !candidateTaken && bestDistance > distance) {
                    bestDistance = distance;
                    best = candidate;
                }
            }
            slot[i] = best;
        }
        taken[i] = slot[i];
    }

    for (int32_t i = 0; i < count; ++i) {
        store<uint32_t>(slots + 4 * static_cast<uint32_t>(i), static_cast<uint32_t>(slot[i]));
        const uint32_t holder = owner_of(context, static_cast<uint32_t>(slot[i]));
        store<float>(holder + kOwnerX, x[i]);
        store<float>(holder + kOwnerZ, z[i]);
        store<float>(holder + kOwnerPointA, pointA[i]);
        store<float>(holder + kOwnerPointB, pointB[i]);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F54A6, team_reassign_blocked_slots, game::player::reassign_blocked_slots)
