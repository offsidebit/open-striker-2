// The player's current target: keeping it while it stays valid and taking a candidate when none is set.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPickPairBest = 0x0C0E41D4;     // player_pick_pair_best(candidate, current) -> preferred one

}  // namespace

// True ("keep the current target") unless the match state's two target slots agree, neither player's owner is flagged
// above 1 for the heading test, and both the first player's heading and its owner's heading are within 12287 (about a
// sixth of a turn) of the target team's heading. Fields: state +28 and +88 words that must be equal, +80 first player
// slot, +36 team index; team +848 second player slot, +88 s16 heading; player +44 word, +1136 float, +3328 owner;
// owner +176 s8 level, +680 s16 heading.
int32_t keep_current_target(ContextPointer context) {
    constexpr uint32_t kStateKey = 28, kStateTeamKey = 88, kStateFirst = 80, kStateTeam = 36;
    constexpr uint32_t kTeamSecond = 848, kTeamHeading = 88;
    constexpr uint32_t kPlayerWord44 = 44, kPlayerSpeed = 1136, kPlayerOwner = 3328;
    constexpr uint32_t kOwnerLevel = 176, kOwnerHeading = 680;
    constexpr int32_t kLevelLimit = 1;
    constexpr int32_t kHeadingLimit = 12287;
    const MatchContext ctx(context);
    const uint32_t state = ctx.state();
    const uint32_t teamKey = load<uint32_t>(state + kStateTeamKey);
    if (teamKey != load<uint32_t>(state + kStateKey)) return 1;

    const uint32_t first = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateFirst)));
    const uint32_t target = ctx.team(static_cast<int32_t>(load<uint32_t>(state + kStateTeam)));
    const uint32_t second = ctx.player(static_cast<int32_t>(load<uint32_t>(target + kTeamSecond)));
    const uint32_t secondOwner = load<uint32_t>(second + kPlayerOwner);
    const uint32_t firstOwner = load<uint32_t>(first + kPlayerOwner);
    if (load<int8_t>(firstOwner + kOwnerLevel) > kLevelLimit) return 1;
    if (load<int8_t>(secondOwner + kOwnerLevel) > kLevelLimit) {
        // Both flagged: compare the magnitudes of the two players' floats.
        float a = load<float>(first + kPlayerSpeed);
        if (0.0f > a) a = -a;
        float b = load<float>(second + kPlayerSpeed);
        if (0.0f > b) b = -b;
        if (b > a) return 1;
    }

    const uint32_t keyedTeam = ctx.team(static_cast<int32_t>(teamKey));
    const auto angle_gap = [](uint32_t from, uint32_t to) {
        const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(from)) - to);
        return static_cast<uint32_t>(static_cast<uint16_t>(difference >= 0 ? difference : -difference));
    };
    const uint32_t gapPlayer = angle_gap(keyedTeam + kTeamHeading, load<uint32_t>(first + kPlayerWord44));
    if (static_cast<int32_t>(gapPlayer) > kHeadingLimit) return 1;
    const uint32_t ownerHeading = static_cast<uint32_t>(load<int16_t>(firstOwner + kOwnerHeading));
    const uint32_t gapOwner = angle_gap(keyedTeam + kTeamHeading, ownerHeading);
    return static_cast<int32_t>(gapOwner) > kHeadingLimit ? 1 : 0;
}

// Stores `candidate` as the AI's target (+0xE0) when there is none (-2) or player_pick_pair_best prefers it to the current one.
void player_set_target_if_free(uint32_t ai, uint32_t candidate) {
    constexpr uint32_t kAiTarget = 0xE0;
    constexpr uint32_t kNoTarget = 0xFFFFFFFE;  // -2
    constexpr uint32_t kFrameBytes = 12;        // r12, r13 and pr
    if (load<uint32_t>(ai + kAiTarget) != kNoTarget) {
        const GuestFrame frame(kFrameBytes);
        if (call_game<uint32_t>(kPickPairBest, candidate, load<uint32_t>(ai + kAiTarget)) != candidate) return;
    }
    store<uint32_t>(ai + kAiTarget, candidate);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C8084, player_keep_current_target, game::player::keep_current_target)
VS2_GAME_FUNCTION(0x0C0E4C18, player_set_target_if_free, game::player::player_set_target_if_free)
