// The last routines of the team dispatch's modes 1 and 3 (team_dispatch.cpp, side_routines): for every player of the
// side's team they bring the player's AI slot record's pending event word (+488) up to date from the word behind it
// (+492) and enqueue it on the second player event queue.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kQueuePush = 0x0C104CD0;       // player_event_queue2_push(player index, state byte)
constexpr uint32_t kTeams = 76;                   // controller: a pointer per side
constexpr uint32_t kObjects = 196;                // controller: 26 pointers to the match objects
constexpr uint32_t kObjectSlotRecord = 3328;      // object: its AI slot record
constexpr uint32_t kRecordPlayer = 4;             // slot record: the player index the events are for
constexpr uint32_t kRecordFlags = 480;            // slot record: word, zero when the player has no pending event
constexpr uint32_t kRecordEvent = 488;            // slot record: the pending event word
constexpr uint32_t kRecordNextEvent = 492;        // slot record: the event word that follows
constexpr uint32_t kTeamPlayers = 4;              // team: the player numbers (11 words, mode 3)
constexpr uint32_t kTeamPlayerCount = 11;
constexpr uint32_t kTeamLastPlayer = 44;          // team: the last player number of the range of mode 1
constexpr uint32_t kIdleEvent = 29;               // mode 3: the event of a player without a pending one

uint32_t slot_record(ContextPointer context, uint32_t player) {
    const uint32_t object = load<uint32_t>(context.address + kObjects + (player << 2));
    return load<uint32_t>(object + kObjectSlotRecord);
}

// The common step: copies the next event over the pending one when they differ, and enqueues the pending one when
// it is not zero.
void enqueue_pending_event(uint32_t record) {
    if (load<uint32_t>(record + kRecordEvent) != load<uint32_t>(record + kRecordNextEvent)) {
        store<uint32_t>(record + kRecordEvent, load<uint32_t>(record + kRecordNextEvent));
    }
    if (load<uint32_t>(record + kRecordEvent) != 0) {
        call_game(kQueuePush, load<uint32_t>(record + kRecordPlayer), load<uint32_t>(record + kRecordEvent));
    }
}

}  // namespace

// team_dispatch_mode3_last @0C0B77E8: for the eleven players listed in the team of `side`.
void dispatch_mode3_last(uint32_t side, ContextPointer context) {
    GuestFrame frame(20);   // r10..r13 and pr
    const uint32_t team = load<uint32_t>(context.address + kTeams + ((side & 0xFF) << 2));
    for (uint32_t list = team + kTeamPlayers; list < team + kTeamPlayers + 4 * kTeamPlayerCount;) {
        const uint32_t record = slot_record(context, load<uint32_t>(list));
        if (load<uint32_t>(record + kRecordFlags) == 0) {
            call_game(kQueuePush, load<uint32_t>(record + kRecordPlayer), kIdleEvent);
        } else {
            enqueue_pending_event(record);
        }
        list += 4;
        if (list < team + kTeamPlayers + 4 * kTeamPlayerCount) loop_back_edge(0x0C0B7804);
    }
}

// team_dispatch_mode1_last @0C0B7E7E: for the player numbers from the team's word +4 up to and including its word
// +44; players without flags are skipped.
void dispatch_mode1_last(uint32_t side, ContextPointer context) {
    GuestFrame frame(20);   // r10..r13 and pr
    const uint32_t team = load<uint32_t>(context.address + kTeams + ((side & 0xFF) << 2));
    // The loop is entered at its test, and the test's branch back to the body is the safe point: every pass has it.
    for (int32_t player = load<int32_t>(team + kTeamPlayers); !(player > load<int32_t>(team + kTeamLastPlayer));
         ++player) {
        loop_back_edge(0x0C0B7E9A);
        const uint32_t record = slot_record(context, static_cast<uint32_t>(player));
        if (load<uint32_t>(record + kRecordFlags) != 0) enqueue_pending_event(record);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0B77E8, team_dispatch_mode3_last, game::match::dispatch_mode3_last)
VS2_GAME_FUNCTION(0x0C0B7E7E, team_dispatch_mode1_last, game::match::dispatch_mode1_last)
