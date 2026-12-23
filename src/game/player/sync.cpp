// Copies between a player record and the two team records through the collision resolver.
#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/player.h"
#include "player/team/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordSide = 8;        // byte in the record: the team it belongs to
constexpr uint32_t kTeamMarkerA = 792, kTeamMarkerB = 796;  // words in a team record
constexpr uint32_t kTeamSlot = 0;          // byte in a team record

}  // namespace

// Runs the resolver over the record's team markers (+792, +796) as two values and writes the results back.
void player_sync_pos_slot(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // r13, r12, pr and 24 bytes of locals
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = ctx.team(load<uint8_t>(record + kRecordSide));
    store<uint32_t>(frame[4], load<uint32_t>(team + kTeamMarkerA));
    store<uint32_t>(frame[0], frame[8]);
    store<uint32_t>(frame[8], load<uint32_t>(team + kTeamMarkerB));
    call::team_reassign_blocked_slots(record,
                                      static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamSlot))), 2u,
                    frame[4]);
    store<uint32_t>(team + kTeamMarkerA, load<uint32_t>(frame[4]));
    store<uint32_t>(team + kTeamMarkerB, load<uint32_t>(load<uint32_t>(frame[0])));
}

// For both teams: the record's own team has both markers resolved together, the other team only its second marker.
void player_sync_pos_vec(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;  // six saved registers, pr and 20 bytes of locals
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    for (int32_t index = 0; index < 2; ++index) {
        const uint32_t team = ctx.team(index);
        if (static_cast<uint32_t>(index) == load<uint8_t>(record + kRecordSide)) {
            store<uint32_t>(frame[0], load<uint32_t>(team + kTeamMarkerA));
            store<uint32_t>(frame[4], load<uint32_t>(team + kTeamMarkerB));
            call::team_reassign_blocked_slots(record,
                            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamSlot))), 2u, frame[0]);
            store<uint32_t>(team + kTeamMarkerA, load<uint32_t>(frame[0]));
            store<uint32_t>(team + kTeamMarkerB, load<uint32_t>(frame[4]));
        } else {
            store<uint32_t>(frame[0], load<uint32_t>(team + kTeamMarkerB));
            call::team_reassign_blocked_slots(record,
                            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamSlot))), 1u, frame[0]);
            store<uint32_t>(team + kTeamMarkerB, load<uint32_t>(frame[0]));
        }
    }
}

// Like player_sync_pos_vec for the three input bytes (+24, +25, +26) of the record: the record's own team resolves
// them as three values, the other team resolves its second marker.
void player_sync_from_input(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;  // six saved registers, pr and 20 bytes of locals
    constexpr uint32_t kInputA = 24, kInputB = 25, kInputC = 26;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    for (int32_t index = 0; index < 2; ++index) {
        const uint32_t team = ctx.team(index);
        if (static_cast<uint32_t>(index) == load<uint8_t>(record + kRecordSide)) {
            store<uint32_t>(frame[0], static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kInputA))));
            store<uint32_t>(frame[4], static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kInputB))));
            store<uint32_t>(frame[8], static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kInputC))));
            call::team_reassign_blocked_slots(record,
                            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamSlot))), 3u, frame[0]);
            store<uint8_t>(record + kInputA, static_cast<uint8_t>(load<uint32_t>(frame[0])));
            store<uint8_t>(record + kInputB, static_cast<uint8_t>(load<uint32_t>(frame[4])));
            store<uint8_t>(record + kInputC, static_cast<uint8_t>(load<uint32_t>(frame[8])));
        } else {
            store<uint32_t>(frame[0], load<uint32_t>(team + kTeamMarkerB));
            call::team_reassign_blocked_slots(record,
                            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamSlot))), 1u, frame[0]);
            store<uint32_t>(team + kTeamMarkerB, load<uint32_t>(frame[0]));
        }
    }
}

// Resolves the record's two flag bytes (+80, +81) against the team markers: for the record's own team the markers
// and the flag bytes are resolved together (two values when the flags agree, otherwise three, with the pair swapped
// when the second marker equals the second flag), for the other team only the second marker is.
void player_sync_flags(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 52;  // six saved registers, pr and 24 bytes of locals
    constexpr uint32_t kFlagA = 80, kFlagB = 81;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t values = frame[4];
    for (int32_t index = 0; index < 2; ++index) {
        const uint32_t team = ctx.team(index);
        const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamSlot)));
        if (static_cast<uint32_t>(index) != load<uint8_t>(record + kRecordSide)) {
            store<uint32_t>(values, load<uint32_t>(team + kTeamMarkerB));
            call::team_reassign_blocked_slots(record, slot, 1u, values);
            store<uint32_t>(team + kTeamMarkerB, load<uint32_t>(values));
            continue;
        }
        store<uint32_t>(values, load<uint32_t>(team + kTeamMarkerA));
        if (load<int8_t>(record + kFlagB) == load<int8_t>(record + kFlagA)) {
            store<uint32_t>(values + 4, load<uint8_t>(record + kFlagB));
            call::team_reassign_blocked_slots(record, slot, 2u, values);
            const uint32_t flag = load<uint32_t>(values + 4);
            store<uint8_t>(record + kFlagA, static_cast<uint8_t>(flag));
            store<uint8_t>(record + kFlagB, static_cast<uint8_t>(flag));
        } else {
            const int32_t matches =
                static_cast<int8_t>(load<uint32_t>(team + kTeamMarkerB) == load<uint8_t>(record + kFlagB) ? 1 : 0);
            store<uint32_t>(frame[0], static_cast<uint32_t>(matches));
            uint32_t second;
            if (matches == 1) {
                store<uint32_t>(values + 4, load<uint8_t>(record + kFlagB));
                second = kFlagA;
            } else {
                store<uint32_t>(values + 4, load<uint8_t>(record + kFlagA));
                second = kFlagB;
            }
            store<uint32_t>(values + 8, load<uint8_t>(record + second));
            call::team_reassign_blocked_slots(record, slot, 3u, values);
            if (static_cast<int32_t>(load<uint32_t>(frame[0])) == 1) {
                store<uint8_t>(record + kFlagB, static_cast<uint8_t>(load<uint32_t>(values + 4)));
                store<uint8_t>(record + kFlagA, static_cast<uint8_t>(load<uint32_t>(values + 8)));
            } else {
                store<uint8_t>(record + kFlagA, static_cast<uint8_t>(load<uint32_t>(values + 4)));
                store<uint8_t>(record + kFlagB, static_cast<uint8_t>(load<uint32_t>(values + 8)));
            }
        }
        store<uint32_t>(team + kTeamMarkerA, load<uint32_t>(values));
        store<uint32_t>(team + kTeamMarkerB, load<uint32_t>(values + 4));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F522A, player_sync_pos_slot, game::player::player_sync_pos_slot)
VS2_GAME_FUNCTION(0x0C0F5422, player_sync_pos_vec, game::player::player_sync_pos_vec)
VS2_GAME_FUNCTION(0x0C0F538A, player_sync_from_input, game::player::player_sync_from_input)
VS2_GAME_FUNCTION(0x0C0F5276, player_sync_flags, game::player::player_sync_flags)
