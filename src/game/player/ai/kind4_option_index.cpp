// Choice of the option index the kind-4 decider uses for a player (table 0x0C12BCB4): the other player taken into
// account is the one the match state names (word +14504 of the state record, or the owner of the side's slot when
// that is -2 or the state's word +4 is 8 or more). The result is 0..7 from how close and how aligned that player is,
// 4 or 5 when the other is in a role that needs covering, and the other's own number in one case.
// The context (r14) is the match context: +4 the state record, +8 a record with a float at +208, +56 the object
// table, +76 team records, +196 player objects.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCompareXSide = 0x0C064578;    // ai_compare_x_side(record, player): -1 or 1

constexpr uint32_t kContextState = 4, kContextShared = 8, kContextObjects = 56, kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kStateOther = 14504;            // word: the player taken into account, -2 for none
constexpr uint32_t kStateMode = 4;                 // word
constexpr uint32_t kSharedRadius = 208;            // float
constexpr uint32_t kTeamOwner = 776;               // word: the player number owning the side's slot

constexpr uint32_t kPlayerNumber = 12;             // s8
constexpr uint32_t kPlayerSide = 14;               // s8: index into the team table
constexpr uint32_t kPlayerPartnerSide = 15;        // s8
constexpr uint32_t kPlayerAngle = 44;              // word: 16-bit heading
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats
constexpr uint32_t kPlayerMotion = 3328;           // word
constexpr uint32_t kPlayerObjectIndex = 68;        // s16: index into the context's object table
constexpr uint32_t kMotionAction = 628;            // embedded action record
constexpr uint32_t kMotionSpeed = 148;             // float
constexpr uint32_t kMotionAngle = 132;             // s16
constexpr uint32_t kObjectCode = 17;               // u8

constexpr float kSlowSpeed = 2.0f, kFastSpeed = 3.0f;
constexpr float kNearSquared = 0x1.f5c28ep+0f;     // 1.96
constexpr uint32_t kAlignedAngle = 2730, kTurnedAngle = 1820;
constexpr int32_t kNoOther = -2;
constexpr int32_t kSavedBytes = 28 + 8;            // registers, return address and locals the original reserved

// |a - b| of two 16-bit headings, as a 16-bit value.
uint32_t angle_difference(int32_t a, int32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

// A signed byte used as a table index, sign-extended the way the original does before scaling it.
uint32_t signed_index(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

int32_t kind4_best_option_index(uint32_t player, ContextPointer context) {
    const uint32_t motion = load<uint32_t>(player + kPlayerMotion);
    int32_t compare;
    {
        GuestFrame frame(kSavedBytes);
        compare = call_game<int32_t>(kCompareXSide, motion + kMotionAction, player);
    }
    const uint32_t flip = static_cast<int8_t>(compare) == 1 ? 0 : 1;

    const uint32_t teams = context.address + kContextTeams;
    const uint32_t state = load<uint32_t>(context.address + kContextState);
    const uint32_t partnerTeam = load<uint32_t>(teams + 4 * signed_index(load<int8_t>(player + kPlayerPartnerSide)));
    const uint32_t partnerSlot = load<uint32_t>(partnerTeam + kTeamOwner);
    const uint32_t named = load<uint32_t>(state + kStateOther);
    uint32_t otherIndex = named;
    if (static_cast<int32_t>(named) == kNoOther || static_cast<int32_t>(load<uint32_t>(state + kStateMode)) >= 8) {
        otherIndex = partnerSlot;
    }
    const uint32_t other = load<uint32_t>(context.address + kContextPlayers + 4 * otherIndex);
    const uint32_t otherMotion = load<uint32_t>(other + kPlayerMotion);

    // Squared distance to the other player, or the shared radius squared when both belong to this side's slot.
    const uint32_t ownTeam = load<uint32_t>(teams + 4 * signed_index(load<int8_t>(player + kPlayerSide)));
    float distance;
    const uint32_t playerNumber = signed_index(load<int8_t>(player + kPlayerNumber));
    const bool playerOwnsSlot = playerNumber == load<uint32_t>(ownTeam + kTeamOwner);
    if (playerOwnsSlot && signed_index(load<int8_t>(other + kPlayerNumber)) == partnerSlot) {
        const uint32_t shared = load<uint32_t>(context.address + kContextShared);
        distance = load<float>(shared + kSharedRadius) * load<float>(shared + kSharedRadius);
    } else {
        g_cpu.fr.f[4] = load<float>(player + kPlayerX) - load<float>(other + kPlayerX);
        g_cpu.fr.f[5] = load<float>(player + kPlayerZ) - load<float>(other + kPlayerZ);
        g_cpu.fr.f[6] = 0.0f;
        g_cpu.fr.f[7] = 0.0f;
        op_fipr(&g_cpu, 1, 1);
        distance = g_cpu.fr.f[7];
    }

    // Close, facing about the same way and turning: 2 or 3.
    const uint32_t headingGap =
        angle_difference(load<uint32_t>(other + kPlayerAngle), load<uint32_t>(player + kPlayerAngle));
    const uint32_t turnGap =
        angle_difference(load<int16_t>(otherMotion + kMotionAngle), load<int16_t>(motion + kMotionAngle));
    if (kSlowSpeed > load<float>(motion + kMotionSpeed) && kNearSquared > distance && headingGap < kAlignedAngle &&
        turnGap > kTurnedAngle) {
        return flip == 0 ? 2 : 3;
    }

    const uint32_t objectSlot = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(other + kPlayerObjectIndex)));
    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * objectSlot);
    const uint8_t code = load<uint8_t>(object + kObjectCode);
    switch (code) {
    case 5:
    case 12:
    case 25:
    case 27:
    case 28: {
        // A role that must stay with its own slot: the other's own number when it is not the named player.
        const int32_t number = load<int8_t>(other + kPlayerNumber);
        if (number != static_cast<int32_t>(named)) return number;
        return flip == 0 ? 4 : 5;
    }
    case 59:
    case 61:
        return flip == 0 ? 4 : 5;
    default:
        if (kFastSpeed > load<float>(motion + kMotionSpeed)) return flip == 0 ? 0 : 1;
        return flip == 0 ? 6 : 7;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06492C, ai_kind4_best_option_index, game::player::kind4_best_option_index)
