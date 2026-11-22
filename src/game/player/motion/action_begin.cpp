// Start of a player action: resets the player's position and the team markers, then lets the player look at every
// player of both teams.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStorePosition = 0x0C0F25F8;   // player_store_pos_xy(player, x, y)
constexpr uint32_t kClearSlotFlags = 0x0C0F0C58;   // team_clear_slot_flags(player)
constexpr uint32_t kActionStepPair = 0x0C0EF36A;   // player_set_action_start_points(player, other player)
constexpr uint32_t kSyncPositionSlot = 0x0C0F522A; // player_sync_pos_slot(player)
constexpr uint32_t kTeamUpdateSlots = 0x0C0F518A;  // team_update_player_float_pairs(player)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &x, &z, cx, cz, radius)
constexpr uint32_t kSetSlot = 0x0C09CB96;          // player_set_action_slot(record, slot)
constexpr uint32_t kSeekPositionStep = 0x0C0A4752; // ai_seek_position_step(record)
constexpr uint32_t kApplyHit = 0x0C0F263C;         // player_set_step_target(action record, player, x, z)

}  // namespace

// Sets the action flag (+10 = 1), clears the word +76 and the position, copies the team's 16-bit value +100 into
// +62 and +60, clears the slot flags, marks each of the two teams (+808: 0 for the player's own team, 1 for the
// other), runs sub_0c0ef36a for this player against each of the 11 players listed in each team (words +4..+44,
// indices into the context's player array), syncs the position slot and finishes with sub_0c0f518a (a tail jump).
// The team byte +8 is re-read for every team, after the per-player calls.
void reset_and_pair_all(uint32_t player, ContextPointer context) {
    constexpr uint32_t kActionFlag = 10;        // byte
    constexpr uint32_t kTeamIndex = 8;          // byte: index into MatchContext::team
    constexpr uint32_t kWord76 = 76;            // word, cleared
    constexpr uint32_t kValueA = 62, kValueB = 60;  // 16-bit copies of the team's value +100
    constexpr uint32_t kTeamValue = 100;        // 16-bit
    constexpr uint32_t kTeamOtherFlag = 808;    // word: 1 when the team is not the player's
    constexpr uint32_t kTeamMembers = 4;        // 11 words: player indices
    constexpr uint32_t kTeamMembersEnd = 48;
    constexpr int32_t kTeams = 2;
    constexpr uint32_t kFrameBytes = 32;  // r8..r13, fr15 and pr

    const MatchContext ctx(context);
    {
        const GuestFrame frame(kFrameBytes);
        store<uint8_t>(player + kActionFlag, 1);
        store<uint32_t>(player + kWord76, 0);
        call_game<void>(kStorePosition, player, 0.0f, 0.0f);

        const uint32_t ownTeam = ctx.team(load<uint8_t>(player + kTeamIndex));
        const int16_t value = load<int16_t>(ownTeam + kTeamValue);
        store<int16_t>(player + kValueA, value);
        store<int16_t>(player + kValueB, value);
        call_game<void>(kClearSlotFlags, player);

        for (int32_t index = 0; index < kTeams; ++index) {
            const uint32_t teamIndex = load<uint8_t>(player + kTeamIndex);
            const uint32_t team = ctx.team(index);
            store<uint32_t>(team + kTeamOtherFlag, static_cast<uint32_t>(index) == teamIndex ? 0u : 1u);
            uint32_t member = team + kTeamMembers;
            do {
                const uint32_t slot = load<uint32_t>(member);
                member += 4;
                const uint32_t other = load<uint32_t>(context.address + 0xC4 + 4 * slot);  // MatchContext::player
                call_game<void>(kActionStepPair, player, other);
            } while (member < team + kTeamMembersEnd);
        }
        call_game<void>(kSyncPositionSlot, player);
    }
    // The original pops its frame and jumps; r0 stays whatever the callee leaves (no caller reads it).
    tail_call_game<void>(kTeamUpdateSlots, player);
}

// Places one player for the action (called for every listed player). A player of the other side whose owner is
// idle (+17 == 0) has its AI record (context +84) set to slot 11 and stepped, and the owner's stored point +524/+528
// becomes its main point +464/+468 and, from there, its second point +456/+460. A player of the action's side takes
// points around the action centre (+28/+32): the team's active slot (+792) at the action angle +60 with radius +92
// (main point) and 2 (second point); the slots named by +80 / +81 at the angle +62 plus or minus 60 degrees with
// radius 10 (both points). Everyone else is handed to sub_0c0f263c.
void place_player_for_action(uint32_t action, uint32_t player, ContextPointer context) {
    constexpr uint32_t kActionSide = 8;             // u8: index into MatchContext::team
    constexpr uint32_t kActionCentreX = 28, kActionCentreZ = 32;  // floats
    constexpr uint32_t kActionAngle = 60, kActionTurn = 62;       // s16 angles
    constexpr uint32_t kActionSlotLeft = 80, kActionSlotRight = 81;  // u8 slots
    constexpr uint32_t kActionRadius = 92;          // float
    constexpr uint32_t kPlayerSlot = 12;            // s8
    constexpr uint32_t kPlayerSide = 14;            // s8
    constexpr uint32_t kPlayerOwner = 0xD00;
    constexpr uint32_t kOwnerIdle = 17;             // s8: 0 = idle
    constexpr uint32_t kOwnerMainX = 464, kOwnerMainZ = 468, kOwnerSecondX = 456, kOwnerSecondZ = 460;
    constexpr uint32_t kOwnerStoredX = 524, kOwnerStoredZ = 528;
    constexpr uint32_t kTeamActiveSlot = 792;       // word
    constexpr uint32_t kCtxAiRecords = 84;          // inline array of AI record pointers, by side
    constexpr uint16_t kSixtyDegrees = 10922, kMinusSixtyDegrees = 54614;
    constexpr uint32_t kFrameBytes = 28;  // r11..r13, fr15, pr and two local floats
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const auto polar = [&](uint32_t angle, float radius) {
        call_game<void>(kPolarOffset, angle & 0xFFFF, frame[kLocalX], frame[kLocalZ],
                        load<float>(action + kActionCentreX), load<float>(action + kActionCentreZ), radius);
    };
    const auto store_point = [&](uint32_t x, uint32_t z) {
        store<float>(owner + x, load<float>(frame[kLocalX]));
        store<float>(owner + z, load<float>(frame[kLocalZ]));
    };
    const auto apply_hit = [&] {
        call_game<void>(kApplyHit, action, player, load<float>(action + kActionCentreX),
                        load<float>(action + kActionCentreZ));
    };

    if (load<int8_t>(player + kPlayerSide) != static_cast<int32_t>(load<uint8_t>(action + kActionSide))) {
        if (load<int8_t>(owner + kOwnerIdle) != 0) return apply_hit();
        const int32_t side = load<int8_t>(player + kPlayerSide);
        const uint32_t ai = load<uint32_t>(context.address + kCtxAiRecords + 4 * static_cast<uint32_t>(side));
        call_game<void>(kSetSlot, ai, 11);
        call_game<void>(kSeekPositionStep, ai);
        store<float>(owner + kOwnerMainX, load<float>(owner + kOwnerStoredX));
        store<float>(owner + kOwnerMainZ, load<float>(owner + kOwnerStoredZ));
        store<float>(owner + kOwnerSecondX, load<float>(owner + kOwnerMainX));
        store<float>(owner + kOwnerSecondZ, load<float>(owner + kOwnerMainZ));
        return;
    }

    const uint32_t team = ctx.team(load<uint8_t>(action + kActionSide));
    const int32_t slot = load<int8_t>(player + kPlayerSlot);
    if (static_cast<int32_t>(load<uint32_t>(team + kTeamActiveSlot)) == slot) {
        polar(static_cast<uint32_t>(load<int16_t>(action + kActionAngle)), load<float>(action + kActionRadius));
        store_point(kOwnerMainX, kOwnerMainZ);
        polar(static_cast<uint32_t>(load<int16_t>(action + kActionAngle)), 1.0f + 1.0f);
    } else {
        constexpr float kSideRadius = 10.0f;
        uint32_t offset;
        if (static_cast<int32_t>(load<uint8_t>(action + kActionSlotLeft)) == load<int8_t>(player + kPlayerSlot)) {
            offset = kSixtyDegrees;
        } else if (static_cast<int32_t>(load<uint8_t>(action + kActionSlotRight)) ==
                   load<int8_t>(player + kPlayerSlot)) {
            offset = kMinusSixtyDegrees;
        } else {
            return apply_hit();
        }
        polar(static_cast<uint32_t>(load<int16_t>(action + kActionTurn)) + offset, kSideRadius);
        store_point(kOwnerMainX, kOwnerMainZ);
    }
    store_point(kOwnerSecondX, kOwnerSecondZ);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EF2C2, player_reset_and_pair_all, game::player::reset_and_pair_all)
VS2_GAME_FUNCTION(0x0C0EF95C, player_place_for_action, game::player::place_player_for_action)
