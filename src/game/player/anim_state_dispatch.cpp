// The last stage of a player's per-frame update (player_frame_update tail-jumps here every frame with the same
// AI record and owning player): decides whether the AI record drives the player's state word (+1228) this frame,
// and which value it writes there, from the current action's code, the team's pending state, the match event and
// the match phase; then mirrors the result into the player's flag bits and clears the team's pending state.
//
// The original keeps MACL on its stack (it multiplies once) and restores it on exit, and none of its callees
// reads MACL, so the rewrite leaves MACL alone. Its locals live in guest stack slots no callee reads; the
// callees are the native rewrites ai_anim_id_46_66_gate, ai_select_state_word and math_mod_int (game_mod).
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/ai/game_float.h"
#include "player/context.h"

namespace vs2::game::player {

// ai_anim_id_46_66_gate (player/ai/animation_gate.cpp) and ai_select_state_word (player/ai/record_updates.cpp).
int32_t ai_anim_id_46_66_gate(uint32_t unused, uint32_t record, ContextPointer context);
void select_state_word(uint32_t record, uint32_t player, uint32_t kind_in, uint32_t mode_in, ContextPointer context);

namespace {

// Match context words (r14).
constexpr uint32_t kCtxWorld = 0x04;       // pointer: world record
constexpr uint32_t kCtxMatchState = 0x08;  // pointer: match state record
constexpr uint32_t kCtxRecord10 = 0x10;    // pointer: record whose word +24 is a player number
constexpr uint32_t kCtxRecord14 = 0x14;    // pointer: record with a 44-byte row per side
constexpr uint32_t kCtxPhase = 0x34;       // pointer: phase record (same word as kCtxClock)

// World record.
constexpr uint32_t kWorldBallOut = 14680;  // s8: 1 while the ball is out of play

// Match state record.
constexpr uint32_t kStatePlayer60 = 60;    // word: a player number, or kNoState
constexpr uint32_t kStateCounter = 72;     // word: a counter taken mod 240
constexpr uint32_t kStatePlayer124 = 124;  // word: a player number
constexpr uint32_t kStateTaker = 176;      // word: a player number (index into the context's players), or kNoState

// Record at context +0x10 and +0x14.
constexpr uint32_t kRecord10Number = 24;    // word: a player number
constexpr uint32_t kRecord14RowSize = 44;   // one row per side
constexpr uint32_t kRecord14RowNumber = 38; // s8 of a row: a player number
constexpr uint32_t kRecord14Number = 126;   // s8: a player number

// Phase record.
constexpr uint32_t kPhaseCode = 16;     // s16: match phase
constexpr uint32_t kPhaseSubCode = 20;  // s16
constexpr uint32_t kPhaseTimer = 36;    // word (signed)
constexpr uint32_t kPhaseParity = 44;   // word: its low bits pick the side that runs this stage

// Control record (context +0x18).
constexpr uint32_t kControlSideIndex = 9;  // u8: index into the context's teams

// Player.
constexpr uint32_t kPlayerNumber = 12;    // s8
constexpr uint32_t kPlayerSide = 14;      // s8: index into the context's teams
constexpr uint32_t kPlayerRank = 20;      // s8: 3 and above compare two parity bits instead of one
constexpr uint32_t kPlayerFlags = 24;     // word
constexpr uint32_t kPlayerHeading = 44;   // word (signed), 32768 = half a turn
constexpr uint32_t kPlayerAnimation = 68; // s16: index into the context's objects
constexpr uint32_t kPlayerStatus = 83;    // s8: bit 7 picks state 30 for action codes 63/64
constexpr uint32_t kPlayerLateral = 1136; // float: compared with +-36.07 for action codes 6/10
constexpr uint32_t kPlayerClock = 1184;   // float: position along the current action
constexpr uint32_t kPlayerRate = 1192;    // float
constexpr uint32_t kPlayerStateWord = 1228;
constexpr uint32_t kPlayerTeam = 0xD00;   // word: the player's own team record
constexpr uint32_t kFlagRunsStage = 0x2000;  // player flags bit 13: lets an off-turn player through
constexpr uint32_t kFlagsDriven = 160;       // player flags set while the record drives the state word

// AI record.
constexpr uint32_t kRecordDescriptor = 0;  // word: descriptor of the current action
constexpr uint32_t kRecordDriving = 46;    // s8: 1 while the record drives the player's state word
constexpr uint32_t kRecordCopy = 252;      // three words copied to the team (+268) when it is under control

// Descriptor and animation object.
constexpr uint32_t kDescriptorId = 0;      // word
constexpr uint32_t kDescriptorCode = 17;   // u8: action code 1..64 (the original's jump table)
constexpr uint32_t kDescriptorPeak = 116;  // float

// Team record (the player's own one, or the context's team of the player's side).
constexpr uint32_t kTeamUnderControl = 236;  // u8: 1 when a human controls the team
constexpr uint32_t kTeamDistance = 148;      // float
constexpr uint32_t kTeamFlag192 = 192;       // s8
constexpr uint32_t kTeamPending = 264;       // word: pending state for the player, kNoState when none
constexpr uint32_t kTeamCopy = 268;          // three words, from the AI record +252
constexpr uint32_t kTeamSetPieceState = 500; // word
constexpr uint32_t kTeamHolder = 776;        // word: number of the player this stage runs for
constexpr uint32_t kTeamAltHolder = 792;     // word
constexpr uint32_t kTeamCode = 836;          // u8
constexpr uint32_t kTeamCodeWord = 838;      // u16

constexpr uint32_t kMatchEvent = 0x0C2E4720;  // u32: 0 in play, else the event
constexpr uint32_t kGlobalSideSwitch = 0x0C2E677C;  // u32: non-zero picks the side through the control record

constexpr uint32_t kNoState = 0xFFFFFFFEu;  // -2
constexpr uint32_t kDefaultState = 25, kStatusState = 30, kTurnStateBase = 26;
constexpr int32_t kEvent10 = 10;
constexpr int32_t kPhase2 = 2, kPhase6 = 6, kPhase9 = 9, kPhase10 = 10, kPhase14 = 14, kPhase16 = 16;
constexpr int32_t kSubCode6 = 6;
constexpr int32_t kExemptIdFirst = 413, kExemptIdLast = 476;
constexpr int32_t kShortRangeFirst = 401, kShortRangeLast = 412;

// Everything the original keeps in its frame across the stage.
struct Stage {
    uint32_t record;  // @(36,r15)
    uint32_t player;  // @(32,r15)
    ContextPointer context;
    uint32_t team;        // @(28,r15): the player's own team record
    uint32_t animation;   // @(24,r15): the context object of the player's animation
    uint32_t sideTeam;    // @(20,r15): the context's team of the player's side
    int8_t kind;          // @(11,r15): 0, 1 (a controlled player's number matches) or 2 (action code 17)
};

uint32_t word(uint32_t address) { return load<uint32_t>(address); }
uint32_t context_record(const Stage& s, uint32_t offset) { return word(s.context.address + offset); }
int32_t phase_code(const Stage& s) { return load<int16_t>(context_record(s, kCtxPhase) + kPhaseCode); }
uint32_t player_number(const Stage& s) { return signed_index(load<int8_t>(s.player + kPlayerNumber)); }
uint32_t side_team(ContextPointer context, uint32_t player) {
    return word(context.address + kCtxTeams + 4 * signed_index(load<int8_t>(player + kPlayerSide)));
}

void set_state(const Stage& s, uint32_t state) {
    store<uint32_t>(s.player + kPlayerStateWord, state);
    store<uint8_t>(s.record + kRecordDriving, 1);
}
void release(const Stage& s) { store<uint8_t>(s.record + kRecordDriving, 0); }

// The team's pending state, when there is one, becomes the player's (true).
bool take_pending(const Stage& s) {
    if (word(s.team + kTeamPending) == kNoState) return false;
    set_state(s, word(s.team + kTeamPending));
    return true;
}

void select_state(const Stage& s, uint32_t mode) {
    select_state_word(s.record, s.player, signed_index(s.kind), mode, s.context);
}

// Whether the stage runs for this player at all (false: the original returns at once).
bool runs_for(uint32_t player, ContextPointer context) {
    const uint32_t number = signed_index(load<int8_t>(player + kPlayerNumber));
    if (word(side_team(context, player) + kTeamHolder) == number) return true;
    if ((word(player + kPlayerFlags) & kFlagRunsStage) == 0) return false;
    const uint32_t parity = word(word(context.address + kCtxPhase) + kPhaseParity);
    if (load<int8_t>(player + kPlayerRank) >= 3) return (number & 3) == (parity & 3);
    return (number & 1) != (parity & 1);
}

// 2 for action code 17, 1 when the player's own team is under control and one of three player numbers is this
// player's, else 0. A controlled team also takes three words of the AI record.
int8_t control_kind(const Stage& s) {
    if (load<uint8_t>(s.team + kTeamUnderControl) != 1) return 0;
    for (uint32_t i = 0; i < 3; ++i) store<uint32_t>(s.team + kTeamCopy + 4 * i, word(s.record + kRecordCopy + 4 * i));
    if (load<uint8_t>(word(s.record + kRecordDescriptor) + kDescriptorCode) == 17) return 2;
    const uint32_t number = player_number(s);
    // muls.w side,44: the product the original leaves in MACL is dropped by its MACL restore.
    const int32_t row = static_cast<int32_t>(load<int8_t>(s.player + kPlayerSide)) * static_cast<int32_t>(kRecord14RowSize);
    const uint32_t rows = context_record(s, kCtxRecord14);
    if (signed_index(load<int8_t>(rows + static_cast<uint32_t>(row) + kRecord14RowNumber)) == number) return 1;
    if (signed_index(load<int8_t>(context_record(s, kCtxRecord14) + kRecord14Number)) == number) return 1;
    if (word(context_record(s, kCtxRecord10) + kRecord10Number) == number) return 1;
    return 0;
}

// Action codes 2, 3, 13, 14, 20..23, 26 without a kind.
void restart_play(const Stage& s) {
    if (take_pending(s)) return;
    const auto ball_out = [&] { return load<int8_t>(context_record(s, kCtxWorld) + kWorldBallOut) == 1; };
    if (load<int8_t>(s.sideTeam + kTeamFlag192) != 1) {
        if (ball_out()) set_state(s, kDefaultState);
        else release(s);
        return;
    }
    const uint32_t chosen = word(context_record(s, kCtxMatchState) + kStatePlayer60);
    if (chosen != kNoState && chosen != player_number(s)) {
        uint32_t state = chosen;
        if (word(s.sideTeam + kTeamHolder) == player_number(s) && !(load<float>(s.team + kTeamDistance) > game_float(0x40400000)))
            state = kDefaultState;  // 3.0
        set_state(s, state);
        return;
    }
    if (ball_out()) set_state(s, kDefaultState);
    else release(s);
}

// Action codes 6 and 10 without a kind.
void turn_or_release(const Stage& s) {
    if (take_pending(s)) return;
    if (ai_anim_id_46_66_gate(s.record, s.player, s.context) == 1) {
        set_state(s, kDefaultState);
        return;
    }
    const int32_t code = load<uint16_t>(s.team + kTeamCodeWord);  // read on entry; nothing in between writes it
    if (load<uint8_t>(s.team + kTeamCode) == 1 && code >= kShortRangeFirst && code <= kShortRangeLast) {
        release(s);
        return;
    }
    const int32_t counter = static_cast<int32_t>(word(context_record(s, kCtxMatchState) + kStateCounter));
    bool turn = game_mod(counter, 240) > 180;
    if (!turn) {
        const int8_t side = load<int8_t>(s.player + kPlayerSide);
        const float lateral = load<float>(s.player + kPlayerLateral);
        const int32_t heading = static_cast<int32_t>(word(s.player + kPlayerHeading));
        if (side == 0) {
            turn = heading > 32768 && lateral > game_float(0x421047AE);  // 36.07
        } else if (side == 1) {
            turn = heading < 32768 && heading != 0 && game_float(0xC21047AE) > lateral;  // -36.07
        }
    }
    if (turn) set_state(s, signed_index(load<int8_t>(s.player + kPlayerSide)) + kTurnStateBase);
    else release(s);
}

// The original's jump table on the descriptor's action code (byte +17, 1..64).
void dispatch_action(const Stage& s) {
    const uint32_t descriptor = word(s.record + kRecordDescriptor);
    switch (load<uint8_t>(descriptor + kDescriptorCode)) {
    case 24:
        if (s.kind != 0) return select_state(s, 0);
        if (phase_code(s) == kPhase6 && word(context_record(s, kCtxMatchState) + kStatePlayer124) == player_number(s))
            return release(s);
        if (!take_pending(s)) set_state(s, kDefaultState);
        return;
    case 17:
        if (s.kind != 0) {
            float limit = game_float(0x40C00000) * load<float>(s.player + kPlayerRate);  // 6.0
            limit = limit + load<float>(word(s.record + kRecordDescriptor) + kDescriptorPeak);
            if (!(load<float>(s.player + kPlayerClock) > limit)) return select_state(s, 1);
        }
        return set_state(s, kDefaultState);
    case 2: case 3: case 13: case 14: case 20: case 21: case 22: case 23: case 26:
        if (s.kind != 0) return select_state(s, 0);
        return restart_play(s);
    case 6: case 10:
        if (s.kind != 0) return select_state(s, 0);
        return turn_or_release(s);
    case 4: case 5: case 11: case 12: case 39: case 44: case 49: case 58: case 60:
    case 27: case 28: case 50: case 54: case 61: case 62:
        if (s.kind != 0) return select_state(s, 1);
        return set_state(s, kDefaultState);
    case 1:
        if (s.kind != 0) return select_state(s, 1);
        if (take_pending(s)) return;
        if (word(s.animation + kDescriptorId) == 562) set_state(s, word(s.team + kTeamSetPieceState));
        return;  // otherwise the driving byte stays as cleared on entry
    case 15: case 16:
        return set_state(s, kDefaultState);
    case 63: case 64:
        if (load<int8_t>(s.player + kPlayerStatus) & 0x80) return set_state(s, kStatusState);
        if (phase_code(s) == kPhase2) return set_state(s, kDefaultState);
        return release(s);
    default:  // 0 and every code the table sends to the release
        return release(s);
    }
}

// Event or phase 10 (a set piece): the taker recorded in the match state decides.
void set_piece_taker(const Stage& s) {
    const uint32_t state = context_record(s, kCtxMatchState);
    if (word(kMatchEvent) == kEvent10 && word(state + kStateTaker) != kNoState && s.kind == 0) {
        store<uint8_t>(s.record + kRecordDriving, 1);
        store<uint32_t>(s.player + kPlayerStateWord, kDefaultState);
        return;
    }
    if (phase_code(s) != kPhase10 || word(state + kStateTaker) == kNoState) return release(s);
    if (load<uint8_t>(s.animation + kDescriptorCode) == 67 && word(s.animation + kDescriptorId) == 604) {
        store<uint8_t>(s.record + kRecordDriving, 1);
        store<uint32_t>(s.player + kPlayerStateWord, word(context_record(s, kCtxMatchState) + kStateTaker));
        return;
    }
    const int32_t timer = static_cast<int32_t>(word(context_record(s, kCtxPhase) + kPhaseTimer));
    if (word(state + kStateTaker) == player_number(s) && timer < 30) {
        store<uint8_t>(s.record + kRecordDriving, 1);
        store<uint32_t>(s.player + kPlayerStateWord, kDefaultState);
        return;
    }
    if (word(state + kStateTaker) == player_number(s) || timer >= 120) return release(s);
    const uint32_t taker = word(s.context.address + kCtxPlayers + (word(state + kStateTaker) << 2));
    // The taker's side byte against this player's number, as the original compares them.
    const bool same = load<int8_t>(taker + kPlayerSide) == load<int8_t>(s.player + kPlayerNumber);
    store<uint8_t>(s.record + kRecordDriving, 1);
    store<uint32_t>(s.player + kPlayerStateWord,
                    same ? word(context_record(s, kCtxMatchState) + kStateTaker) : kDefaultState);
}

// Phase 10 overrides by the player's animation.
void set_piece_animation(const Stage& s) {
    switch (load<int16_t>(s.player + kPlayerAnimation)) {
    case 473: case 636:
        store<uint8_t>(s.record + kRecordDriving, 1);
        store<uint32_t>(s.player + kPlayerStateWord, word(s.team + kTeamSetPieceState));
        return;
    case 563: case 562:
        store<uint8_t>(s.record + kRecordDriving, 1);
        store<uint32_t>(s.player + kPlayerStateWord, word(context_record(s, kCtxMatchState) + kStateTaker));
        return;
    case 629: case 626:
        return release(s);
    default:
        return;
    }
}

// Phase 9 with sub-code 6: the holder of the relevant team drives every other player's state word.
void phase9_holder(const Stage& s) {
    uint32_t holder;
    if (word(kGlobalSideSwitch) != 0) {
        const uint32_t index = load<uint8_t>(context_record(s, kCtxControlRecord) + kControlSideIndex);
        holder = word(word(s.context.address + kCtxTeams + 4 * index) + 4);
    } else {
        holder = word(side_team(s.context, s.player) + kTeamAltHolder);
    }
    if (holder == player_number(s)) return;
    store<uint8_t>(s.record + kRecordDriving, 1);
    store<uint32_t>(s.player + kPlayerStateWord, holder);
}

// Match event and phase overrides after the action dispatch.
void apply_match_overrides(const Stage& s) {
    if (word(kMatchEvent) == kEvent10 || phase_code(s) == kPhase10) {
        set_piece_taker(s);
        if (phase_code(s) == kPhase10) return set_piece_animation(s);
    }
    const int32_t phase = phase_code(s);
    if (phase == kPhase14 || phase == kPhase16) return release(s);
    if (phase == kPhase9 && load<int16_t>(context_record(s, kCtxPhase) + kPhaseSubCode) == kSubCode6) phase9_holder(s);
}

}  // namespace

// player_anim_state_dispatch
void anim_state_dispatch(uint32_t record, uint32_t player, ContextPointer context) {
    if (!runs_for(player, context)) return;

    Stage s{record, player, context, 0, 0, 0, 0};
    s.team = word(player + kPlayerTeam);
    s.animation = word(word(context.address + kCtxObjects) +
                       4 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerAnimation))));
    s.sideTeam = side_team(context, player);
    const int8_t wasDriving = load<int8_t>(record + kRecordDriving);
    const uint32_t oldState = word(player + kPlayerStateWord);
    release(s);
    s.kind = control_kind(s);

    const int32_t id = static_cast<int32_t>(word(word(record + kRecordDescriptor) + kDescriptorId));
    if (!(id >= kExemptIdFirst && id <= kExemptIdLast)) dispatch_action(s);
    apply_match_overrides(s);

    const int8_t driving = load<int8_t>(record + kRecordDriving);
    if (driving != wasDriving || (driving == 1 && word(player + kPlayerStateWord) != oldState)) {
        const uint32_t flags = word(player + kPlayerFlags);
        store<uint32_t>(player + kPlayerFlags, driving == 1 ? flags | kFlagsDriven : flags & ~kFlagsDriven);
    }
    store<uint32_t>(s.team + kTeamPending, kNoState);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05D2BC, player_anim_state_dispatch, game::player::anim_state_dispatch)
