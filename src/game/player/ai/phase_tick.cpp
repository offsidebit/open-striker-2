// The per-frame tick of a player state record (the record player_set_slot, player_set_action_slot, works on; see
// state_init.cpp): the match phase (s16 +16 of the context's +52 record) may first move the record to slot 8 or 10,
// push a ball event and set a target, then a per-team countdown is kept, and the tick ends in player_ai_tick for
// the record's player. The record holds a subject record (+0, whose s16 +68 is an action id) and the player it
// drives (+4). Which game situations the phases are has not been established; they are named by number.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// State record.
constexpr uint32_t kStateSubject = 0;     // word: subject record
constexpr uint32_t kStatePlayer = 4;      // word: the player the record drives
constexpr uint32_t kStateSlot = 8;        // u8: current slot
constexpr uint32_t kStateFlag = 9;        // byte
constexpr uint32_t kStateCode = 11;       // byte
constexpr uint32_t kStateWord36 = 36, kStateWord40 = 40, kStateWord48 = 48, kStateWord64 = 64;
constexpr uint32_t kStateLatched = 60;    // s8: set once the team countdown was started
constexpr uint32_t kStateByte100 = 100, kStateByte102 = 102;
constexpr uint32_t kStateTargetValue = 116;  // word: value handed to the target setter
constexpr uint32_t kStateHalf120 = 120;      // s16

// Subject record.
constexpr uint32_t kSubjectSide = 12;      // s8 side id (compared with world words)
constexpr uint32_t kSubjectTeam = 14;      // s8 index of the team in the context
constexpr uint32_t kSubjectTeamSlot = 15;  // s8
constexpr uint32_t kSubjectEventWord = 44; // word handed to the event insert
constexpr uint32_t kSubjectAction = 68;    // s16
constexpr int16_t kActionWatched = 691;

// Player record.
constexpr uint32_t kPlayerTargetCode = 132;  // word passed to player_set_target_pos
constexpr uint32_t kPlayerGate = 766;        // u8: 75 or more skips the event

// Team record.
constexpr uint32_t kTeamTargetValue = 100;  // u16
constexpr uint32_t kTeamDirection = 76;     // float: a sign factor for x

// Match context, world and match records.
constexpr uint32_t kContextWorld = 4, kContextMatchState = 8, kContextOptions = 12, kContextMatch = 52;
constexpr uint32_t kContextTeams = 76, kContextPlayers = 196;
constexpr uint32_t kWorldMode = 0;          // s8: 2 enables the events
constexpr uint32_t kWorldSide = 14504;      // word compared with the subject's side
constexpr uint32_t kWorldBallNow = 14488;   // word: the ball's current sample (x +8, y +12, z +16)
constexpr uint32_t kWorldCountSide = 14752; // word: the side the countdown is about
constexpr uint32_t kMatchPhase = 16, kMatchSubPhase = 20;  // s16
constexpr uint32_t kMatchStateIndex = 176;  // word: a player index, -2 for none
constexpr uint32_t kOptionsTeams = 36, kOptionsTeamSize = 36, kOptionsCardFlag = 24;  // byte per team
constexpr uint32_t kSampleX = 8, kSampleY = 12, kSampleZ = 16;

constexpr uint32_t kMatchEvent = 0x0C2E4720;    // u32: the current match event
constexpr uint32_t kEventCountdown = 10;
constexpr uint32_t kTeamCountdowns = 0x0C25B74C;  // s16 per team
constexpr int16_t kCountdownStart = 20;

constexpr uint32_t kClearState = 0x0C09C840;    // player_clear_state_record(record)
constexpr uint32_t kSetSlot = 0x0C09CB96;       // player_set_action_slot(record, slot); reads the context
constexpr uint32_t kPushEvent = 0x0C070C16;     // match_ring_begin_at_point(world, x, y, z)
constexpr uint32_t kMarkPass = 0x0C0A48AE;      // ai_mark_pass_candidates(subject, 6, 1)
constexpr uint32_t kInsertEvent = 0x0C070FA8;   // match_ring_launch(world, side, word, 0, time, 0, 0)
constexpr uint32_t kClearCard = 0x0C0EAA64;     // hud_clear_player_card()
constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(player, mode, value, x, z)
constexpr uint32_t kTeamStat = 0x0C0E883E;      // team_stat_inc_02(team slot)
constexpr uint32_t kAiTick = 0x0C0E66DC;        // player_ai_tick(player)

constexpr int32_t kSlotPhase2 = 8, kSlotOther = 10;
constexpr int32_t kMarkCount = 6, kMarkFlag = 1;
constexpr int32_t kTargetMode = 4;
constexpr float kEventTimePhase2 = 0x1.1C71C6p-2f;  // game value 0.277777761
constexpr float kEventTimeOther = 0x1.1C71C6p+0f;   // game value 1.11111104
constexpr float kTargetDepth = 0x1.999998p+5f;      // game value 51.1999969
constexpr uint8_t kCodePhase12 = 7;

}  // namespace

// ai_phase_tick (see the file comment).
void phase_tick(uint32_t state, ContextPointer context) {
    constexpr uint32_t kLocalWorld = 0;
    const uint32_t ctx = context.address;
    const uint32_t subject = load<uint32_t>(state + kStateSubject);
    const uint32_t player = load<uint32_t>(state + kStatePlayer);
    const auto world = [&] { return load<uint32_t>(ctx + kContextWorld); };
    const auto team_of_subject = [&] {
        return load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(subject + kSubjectTeam));
    };
    {
        GuestFrame frame(36);  // six saved registers, a saved float, the return address and a local
        // The ball event (at the ball's current sample) and the pass marks of the event phases.
        const auto push_events = [&](float time) {
            const uint32_t eventWorld = world();
            store<uint32_t>(frame[kLocalWorld], eventWorld);
            const uint32_t sample = load<uint32_t>(eventWorld + kWorldBallNow);
            call_game<void>(kPushEvent, load<uint32_t>(frame[kLocalWorld]), load<float>(sample + kSampleX),
                            load<float>(sample + kSampleY), load<float>(sample + kSampleZ));
            call_game<void>(kMarkPass, subject, kMarkCount, kMarkFlag);
            call_game<void>(kInsertEvent, world(), static_cast<int32_t>(load<int8_t>(subject + kSubjectSide)),
                            load<uint32_t>(subject + kSubjectEventWord), 0, time, 0.0f, 0.0f);
        };
        const auto enter_slot = [&](int32_t slot) {
            call_game<void>(kClearState, state);
            call_game<void>(kSetSlot, state, slot);
        };
        const auto other_phase = [&] {
            if (load<uint8_t>(state + kStateSlot) == kSlotOther) return;
            enter_slot(kSlotOther);
            store<uint8_t>(state + kStateFlag, 1);
            if (load<int8_t>(world() + kWorldMode) != 2) return;
            push_events(kEventTimeOther);
        };

        const int16_t phase = load<int16_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPhase);
        switch (phase) {
            case 2: {
                if (load<int16_t>(subject + kSubjectAction) == kActionWatched &&
                    load<uint8_t>(state + kStateSlot) != kSlotPhase2) {
                    enter_slot(kSlotPhase2);
                    store<uint8_t>(state + kStateFlag, 1);
                    store<uint32_t>(state + kStateWord36, 1);
                }
                const uint32_t w = world();
                if (load<int8_t>(w + kWorldMode) != 2) break;
                if (load<uint32_t>(w + kWorldSide) !=
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(subject + kSubjectSide)))) {
                    break;
                }
                if (load<uint8_t>(player + kPlayerGate) >= 75) break;
                push_events(kEventTimePhase2);
                const uint32_t options = load<uint32_t>(ctx + kContextOptions);
                const int32_t team = load<int8_t>(subject + kSubjectTeam);
                if (load<int8_t>(options + kOptionsTeams + kOptionsTeamSize * team + kOptionsCardFlag) == 0) break;
                call_game<void>(kClearCard);
                break;
            }
            case 9:
                if (load<int16_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSubPhase) == 6) {
                    other_phase();
                    break;
                }
                if (load<int16_t>(subject + kSubjectAction) != kActionWatched) break;
                if (load<uint32_t>(state + kStateWord40) == 0) {
                    const uint32_t value = load<uint16_t>(team_of_subject() + kTeamTargetValue);
                    store<uint32_t>(state + kStateTargetValue, value);
                    call_game<void>(kSetTargetPos, player, kTargetMode, value, 0.0f, 0.0f);
                }
                store<uint32_t>(state + kStateWord40, 1);
                store<uint32_t>(state + kStateWord48, 1);
                store<uint32_t>(state + kStateWord64, 1);
                store<int16_t>(state + kStateHalf120, 0);
                break;
            case 10:
            case 19:
            case 14:
            case 20:
            case 6:
            case 23: other_phase(); break;
            case 12: {
                if (load<uint8_t>(state + kStateSlot) == kSlotOther) break;
                const float depth = load<float>(team_of_subject() + kTeamDirection) * kTargetDepth;
                call_game<void>(kSetTargetPos, player, kTargetMode, load<uint32_t>(player + kPlayerTargetCode), depth,
                                0.0f);
                enter_slot(kSlotOther);
                store<uint8_t>(state + kStateCode, kCodePhase12);
                store<uint8_t>(state + kStateFlag, 1);
                break;
            }
            default: break;
        }

        // The team countdown: started (at 20, with team_stat_inc_02) once per record during match event 10 when the
        // match state's player is on the counted side, as is the subject's team slot.
        // The countdown's address is taken afresh from the subject's team byte each time, as the original does.
        const auto countdown = [&] { return kTeamCountdowns + 2 * load<int8_t>(subject + kSubjectTeam); };
        if (load<uint32_t>(kMatchEvent) == kEventCountdown) {
            store<uint8_t>(state + kStateByte100, 0);
            store<uint8_t>(state + kStateByte102, 0);
            const int32_t countedSide = load<int32_t>(world() + kWorldCountSide);
            const uint32_t matchState = load<uint32_t>(ctx + kContextMatchState);
            if (load<int8_t>(state + kStateLatched) == 0 && load<int16_t>(countdown()) == 0 &&
                load<int16_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPhase) != 9 &&
                load<int32_t>(matchState + kMatchStateIndex) != -2) {
                const uint32_t index = load<uint32_t>(matchState + kMatchStateIndex);
                const uint32_t indexed = load<uint32_t>(ctx + kContextPlayers + 4 * index);
                if (load<int8_t>(indexed + kSubjectTeam) == countedSide &&
                    load<int8_t>(subject + kSubjectTeamSlot) == countedSide) {
                    call_game<void>(kTeamStat, static_cast<int32_t>(load<int8_t>(subject + kSubjectTeamSlot)));
                    store<uint8_t>(state + kStateLatched, 1);
                    store<int16_t>(countdown(), kCountdownStart);
                }
            }
        }
        if (load<uint16_t>(countdown()) != 0) {
            store<int16_t>(countdown(), static_cast<int16_t>(load<int16_t>(countdown()) - 1));
        }
    }
    tail_call_game<void>(kAiTick, player);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09CBD2, ai_phase_tick, game::player::phase_tick)
