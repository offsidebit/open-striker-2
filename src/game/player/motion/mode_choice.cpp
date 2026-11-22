// The mode byte of a player's AI record (+0xE4): player_refresh_slot_ai_mode stores what player_choose_mode_e4 returns,
// 1 or 2, or the byte's current value when nothing calls for a change. The opponent it is weighed against is the
// active player of the other team.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kField78Inactive = 0x0C0E52A4;  // player_get_field78_inactive(owner) -> s8
constexpr uint32_t kField78Active = 0x0C0E52C2;    // player_get_field78_active(owner) -> s8
constexpr uint32_t kTraitSet = 0x0C0BD338;         // player_object_trait_set(player) -> 1 when set
constexpr uint32_t kCanAct = 0x0C0BD282;           // player_can_act(player) -> 1 when it may act
constexpr uint32_t kPairCheckB = 0x0C0E3D12;       // player_pair_check_lerp_and_intersection(player, opponent) -> 1
constexpr uint32_t kPairCheckA = 0x0C0E3968;       // player_pair_check_polar_and_intersection(player, opponent) -> 1
constexpr uint32_t kLerpFraction = 0x0C10A02A;     // math_lerp_frac16(fraction, from, to) -> float

// Fields of the player.
constexpr uint32_t kPlayerSlot = 12;           // s8
constexpr uint32_t kPlayerTeamPosition = 13;   // s8: index within the team, 0 for its first player
constexpr uint32_t kPlayerTeam = 14;           // s8: index into MatchContext::team
constexpr uint32_t kPlayerOtherTeam = 15;      // s8
constexpr uint32_t kPlayerHeading = 44;        // word, compared as a halfword
constexpr uint32_t kPlayerActionIndex = 68;    // s16: index into MatchContext::object_array
constexpr uint32_t kPlayerFlags83 = 83;        // u8; bit 0x80 forces mode 1
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerOwner = 3328;        // pointer: the player's AI record

// Fields of the AI record.
constexpr uint32_t kOwnerLatch208 = 208;       // s8
constexpr uint32_t kOwnerMode = 228;           // s8: the mode byte this routine chooses
constexpr uint32_t kOwnerUseOwnPoints = 236;   // u8
constexpr uint32_t kOwnerValue248 = 248, kOwnerValue252 = 252;  // floats
constexpr uint32_t kOwnerTargetDistance = 544;  // float

// Fields of a team record.
constexpr uint32_t kTeamFlag192 = 192;         // s8
constexpr uint32_t kTeamActiveSlot = 776;      // word
constexpr uint32_t kTeamSlot816 = 816;         // word: a player slot

constexpr uint32_t kMatchStateSide = 52;       // word of the match state record: a team index

}  // namespace

// player_choose_mode_e4 @0C0BD030 (the first argument is not used). Mode 1 while the match state code is non-zero,
// the player's flag 0x80 (+83) or its object trait is set, or it may act; the current mode while the team's +816
// names the player, the record takes its own points, its +0x78 field is 7 or 8, or its action code is 3. Otherwise
// the target distance (+544) decides against 4 - beyond it mode 2 - after, for a player other than its team's first,
// checks against the other team's active player: pair checks, a heading within a sixth of a turn and a distance
// inside a heading-dependent reach, and finally its record's +252 against this one's +248.
int32_t player_choose_mode_e4(uint32_t /*unused*/, uint32_t player, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 52;  // five registers, fr15, fr12, pr and 20 bytes of locals
    constexpr int32_t kModeOne = 1, kModeTwo = 2;
    constexpr int8_t kField78Seven = 7, kField78Eight = 8;
    constexpr uint32_t kActionCodeKept = 3;
    constexpr uint8_t kPlayerFlagForce = 0x80;
    constexpr float kFarTarget = 4.0f;
    constexpr uint16_t kHeadingWindow = 10922;  // a sixth of a turn
    constexpr float kReachNear = 4.0f, kReachFar = -6.5f;
    const float kCoincidentSquared = float_from_bits(0x33D6BF94);  // 1e-7

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    if (load<uint32_t>(ctx.state()) != 0) return kModeOne;

    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));
    const uint32_t action =
        load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerActionIndex)));
    const uint32_t otherTeam = ctx.team(load<int8_t>(player + kPlayerOtherTeam));
    const uint32_t opponent = ctx.player(load<int32_t>(otherTeam + kTeamActiveSlot));
    const uint32_t opponentOwner = load<uint32_t>(opponent + kPlayerOwner);
    const int8_t currentMode = load<int8_t>(owner + kOwnerMode);
    const int8_t inactiveField = static_cast<int8_t>(call_game<int32_t>(kField78Inactive, owner));
    const int8_t activeField = static_cast<int8_t>(call_game<int32_t>(kField78Active, owner));
    const auto far_target = [&] { return load<float>(owner + kOwnerTargetDistance) > kFarTarget; };
    const auto by_distance = [&] { return far_target() ? kModeTwo : kModeOne; };

    if ((load<uint8_t>(player + kPlayerFlags83) & kPlayerFlagForce) != 0) return kModeOne;
    if (call_game<int32_t>(kTraitSet, player) == 1) return kModeOne;
    if (load<int32_t>(team + kTeamSlot816) == load<int8_t>(player + kPlayerSlot)) return currentMode;
    if (load<uint8_t>(owner + kOwnerUseOwnPoints) == 1) return currentMode;
    const uint8_t inactive = static_cast<uint8_t>(inactiveField);
    if (inactive == kField78Seven || inactive == kField78Eight) return currentMode;
    if (load<uint32_t>(action) == kActionCodeKept) return currentMode;
    if (call_game<int32_t>(kCanAct, player) == 1) return kModeOne;

    if (load<int8_t>(player + kPlayerTeamPosition) == 0) return by_distance();

    if (load<int32_t>(ctx.state() + kMatchStateSide) == load<int8_t>(player + kPlayerTeam)) {
        if (load<int8_t>(team + kTeamFlag192) != 0) return currentMode;
        if (inactive == 0) return by_distance();
        if (load<int32_t>(team + kTeamActiveSlot) == load<int8_t>(player + kPlayerSlot) &&
            load<int8_t>(owner + kOwnerLatch208) != 0) {
            if (call_game<int32_t>(kPairCheckB, player, opponent) == 1) return kModeOne;
            if (call_game<int32_t>(kPairCheckA, player, opponent) == 1) return kModeOne;
        }
        if (far_target()) return kModeTwo;
        return load<int8_t>(owner + kOwnerLatch208) != 0 ? kModeOne : currentMode;
    }

    if (load<int8_t>(team + kTeamFlag192) != 1) return currentMode;
    if (activeField == 0) return by_distance();
    if (far_target()) return kModeTwo;

    const int32_t headingDifference =
        static_cast<int16_t>(load<uint32_t>(player + kPlayerHeading) - load<uint32_t>(opponent + kPlayerHeading));
    const uint16_t headingGap = static_cast<uint16_t>(headingDifference >= 0 ? headingDifference : -headingDifference);
    if (headingGap < kHeadingWindow) {
        const float dx = load<float>(opponent + kPlayerX) - load<float>(player + kPlayerX);
        const float dz = load<float>(opponent + kPlayerZ) - load<float>(player + kPlayerZ);
        const float dzSquared = dz * dz;
        const float squared = dx * dx + dzSquared;
        const float distance = kCoincidentSquared > squared ? 0.0f : std::sqrt(squared);
        const float reach = call_game<float>(kLerpFraction, static_cast<uint32_t>(headingGap), kReachNear, kReachFar);
        if (reach > distance && call_game<int32_t>(kPairCheckA, player, opponent) == 1) return kModeOne;
    }
    return load<float>(opponentOwner + kOwnerValue252) > load<float>(owner + kOwnerValue248) ? kModeOne : kModeTwo;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BD030, player_choose_mode_e4, game::player::player_choose_mode_e4)
