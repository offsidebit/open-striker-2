// Queuing of a team's player events: two of the per-team handlers the dispatcher at 0C104EBE calls with a
// team index. Both queue the state event of the team's lead player (team +0x308) and may then push an event with a
// point on the second queue.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines.
constexpr uint32_t kQueue2Push = 0x0C104CD0;        // player_event_queue2_push(player index, state)
constexpr uint32_t kQueue2PushValues = 0x0C104E0E;  // player_event_queue2_push_values(code, player, x, z)
constexpr uint32_t kEnqueueEvent9 = 0x0C105C8E;     // player_enqueue_event9(player index)
constexpr uint32_t kFindSlotByProbe = 0x0C105BD6;   // player_find_slot_by_probe(player, x, z) -> index or -2
constexpr uint32_t kFindNearest = 0x0C0E1B1A;       // team_find_nearest_excl1(team, excluded, 0, x, z) -> index

constexpr int32_t kNone = -2;          // "no player" as the finders return it
constexpr int32_t kDefaultState = 5;   // state queued when nothing else applies

// Team record fields.
constexpr uint32_t kTeamHolder = 0x04;  // word: a player index, compared with the players found below
constexpr uint32_t kTeamLead = 0x308;   // word: index of the team's lead player in the context's player array

// Player and AI record fields.
constexpr uint32_t kPlayerIndex = 0x0C;   // s8: the player's index as the event queues take it
constexpr uint32_t kPlayerAi = 0xD00;     // word: the AI record
constexpr uint32_t kAiPendingState = 0x79;  // s8: a state to queue instead of the default

// World record fields (context +0x04).
constexpr uint32_t kWorldClock = 0x04;       // word: compared with 90
constexpr uint32_t kWorldFlag = 0x3958;      // s8: 1 selects state 9 (through player_enqueue_event9)
constexpr uint32_t kWorldPointX = 0x395C, kWorldPointZ = 0x3960;  // floats: the probe point

uint32_t team_record(ContextPointer context, uint32_t team_index) {
    return MatchContext(context).team(static_cast<int32_t>(team_index & 0xFF));
}

bool world_flag_set(ContextPointer context) {
    return load<int8_t>(MatchContext(context).world() + kWorldFlag) == 1;
}

// Queues the given player's state event: its AI's pending state when there is one, otherwise state 9 when the world
// flag is set, otherwise the default state.
void queue_player_state(uint32_t player, ContextPointer context) {
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    if (load<int8_t>(ai + kAiPendingState) != 0) {
        call_game<void>(kQueue2Push, static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)),
                        static_cast<int32_t>(load<int8_t>(ai + kAiPendingState)));
    } else if (world_flag_set(context)) {
        call_game<void>(kEnqueueEvent9, static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)));
    } else {
        call_game<void>(kQueue2Push, static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)), kDefaultState);
    }
}

uint32_t lead_player(uint32_t team, ContextPointer context) {
    return MatchContext(context).player(static_cast<int32_t>(load<uint32_t>(team + kTeamLead)));
}

}  // namespace

// The team's events while the match state (context +0x08, word +4) is 8: the lead player's state event, then - when
// the world flag is set and the state's word +0xD8 is 1 - a code-1 event with the world's probe point for the
// team-mate player_find_slot_by_probe picks. In any other state: state 9 for the player named at [context +0x10]+0x18
// while the world clock is below 90, then, unless that player is the lead one, its state 9 or default event.
void team_queue_lead_events(uint32_t team_index, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 16;  // r12, r13, pr and a slot
    constexpr uint32_t kStateCode = 0x04, kStateProbeEnable = 0xD8;
    constexpr int32_t kProbeState = 8;
    constexpr int32_t kClockLimit = 90;
    constexpr uint32_t kCtxNamedRecord = 0x10;  // pointer: record whose word +0x18 is a player index
    constexpr uint32_t kNamedPlayer = 0x18;
    constexpr int32_t kProbeCode = 1;
    const MatchContext match(context);
    const uint32_t team = team_record(context, team_index);
    const uint32_t player = lead_player(team, context);

    if (load<int32_t>(match.state() + kStateCode) != kProbeState) {
        if (load<int32_t>(match.world() + kWorldClock) < kClockLimit) {
            const GuestFrame frame(kFrameBytes);
            const uint32_t named = load<uint32_t>(context.address + kCtxNamedRecord);
            call_game<void>(kEnqueueEvent9, load<uint32_t>(named + kNamedPlayer));
        }
        const uint32_t current = load<uint32_t>(load<uint32_t>(context.address + kCtxNamedRecord) + kNamedPlayer);
        if (current == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)))) return;
        if (world_flag_set(context)) {
            tail_call_game<void>(kEnqueueEvent9, static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)));
        } else {
            tail_call_game<void>(kQueue2Push, static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)),
                                 kDefaultState);
        }
        return;
    }

    float x, z;
    int32_t found;
    {
        const GuestFrame frame(kFrameBytes);
        queue_player_state(player, context);
        if (!world_flag_set(context) || load<uint32_t>(match.state() + kStateProbeEnable) != 1) return;
        const uint32_t world = match.world();
        store<uint32_t>(frame[0], world);  // the original parks the world record in its frame slot
        found = call_game<int32_t>(kFindSlotByProbe, player, load<float>(world + kWorldPointX),
                                   load<float>(world + kWorldPointZ));
        if (found == kNone) return;
        const uint32_t reloaded = match.world();
        store<uint32_t>(frame[0], reloaded);
        z = load<float>(reloaded + kWorldPointZ);
        x = load<float>(reloaded + kWorldPointX);
    }
    tail_call_game<void>(kQueue2PushValues, found, kProbeCode, x, z);
}

// The team's events for its current entry in the context's 0x2C-byte table (context +0x14, indexed by the team):
// unless the entry's player (+0x26) is the team's holder, the lead player's state event; then, for the entry's target
// (+0x27, or the nearest team-mate to the entry's point other than +0x26 when it is -2), a code-8 event with the
// entry's point (+0x00, +0x04) - unless that target is the holder.
void team_queue_entry_events(uint32_t team_index, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // r8..r13, fr14, fr15, pr and macl
    constexpr uint32_t kCtxEntries = 0x14;
    constexpr uint32_t kEntrySize = 0x2C;
    constexpr uint32_t kEntryX = 0x00, kEntryZ = 0x04, kEntryPlayer = 0x26, kEntryTarget = 0x27;
    constexpr int32_t kEntryCode = 8;
    const uint32_t team = team_record(context, team_index);
    int32_t target;
    float x, z;
    {
        // The original saves MACL on entry and restores it before its tail jump; its own product stays inside.
        const SavedMacl savedMacl;
        const GuestFrame frame(kFrameBytes);
        const uint32_t entry =
            load<uint32_t>(context.address + kCtxEntries) + multiply_u16(kEntrySize, team_index & 0xFF);
        const int32_t entry_player = load<int8_t>(entry + kEntryPlayer);
        x = load<float>(entry + kEntryX);
        target = load<int8_t>(entry + kEntryTarget);
        z = load<float>(entry + kEntryZ);
        if (static_cast<uint32_t>(entry_player) != load<uint32_t>(team + kTeamHolder)) {
            queue_player_state(lead_player(team, context), context);
        }
        if (target == kNone) {
            target = call_game<int32_t>(kFindNearest, team_index & 0xFF, entry_player, 0, x, z);
        }
        if (load<uint32_t>(team + kTeamHolder) == static_cast<uint32_t>(target)) return;
    }
    tail_call_game<void>(kQueue2PushValues, target, kEntryCode, x, z);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1054D8, team_queue_lead_events, game::player::team_queue_lead_events)
VS2_GAME_FUNCTION(0x0C105606, team_queue_entry_events, game::player::team_queue_entry_events)
