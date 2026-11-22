// The AI record's state byte (+24) as the pass logic sets it: after an invalid pass request has been cancelled,
// the requested pass kind (+28: 2, 3 or 4; -1 when cleared by player_clear_pass_state) is turned into a state code
// 1..4, or the state is cleared, from the match situation.
#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

using gfx::vector_unit::planar_length_squared;

constexpr uint32_t kClearPassState = 0x0C0E75AC;   // player_clear_pass_state(ai)
constexpr uint32_t kTrackIntercept = 0x0C0BCA84;   // ai_track_intercept_point(target, player, &x, &z)

// Context words besides context.h's.
constexpr uint32_t kCtxWorld = 0x04, kCtxMatchState = 0x08, kCtxPassRecord = 0x10, kCtxPlayRecord = 0x14;
constexpr uint32_t kWorldMode = 14680;             // s8: 1 takes states 2, 3 and 1 without the holder tests
// The match state record (context +8).
constexpr uint32_t kMatchHolder = 60;              // s32: a player index, -2 for none
constexpr uint32_t kMatchCounter = 100;            // s32: state 4 needs at least 10
constexpr uint32_t kMatchMarked = 224;             // s32: compared with the AI record's +4 index
constexpr uint32_t kMatchLevel = 232;              // u32: 4 or more allows state 4
// The pass record (context +16): two words that block the 3 codes (+0 for the object gate, +4 for the pass kind).
// Record and field names here come from their use in this function.
constexpr uint32_t kPassBlockGate = 0, kPassBlock = 4;
// The play record (context +20): two bytes, -2 meaning none.
constexpr uint32_t kPlayFirst = 126, kPlaySecond = 127;
// The clock record (context +52).
constexpr uint32_t kClockPending = 0;              // u8: set when the pass state must be cleared first
constexpr uint32_t kClockCleared = 1;              // u8
constexpr uint32_t kClockKind = 16;                // s16: 7 and 8 have a time limit
constexpr uint32_t kClockTime = 32;                // s32
constexpr uint32_t kClockLimitMode = 60;           // s32: 0, 1 or other - the margin before the limit
constexpr int32_t kClockLimit = 360;
constexpr uint32_t kObjectGate = 19;               // u8 of the player's object record: 1, 2, 4 (3) clear the state
constexpr int32_t kMinimumCounter = 10;
constexpr uint32_t kMinimumLevel = 4;

// The AI record.
constexpr uint32_t kAiPlayer = 0;                  // the player record
constexpr uint32_t kAiIndex = 4;
constexpr uint32_t kAiTeamByte = 12, kAiOtherTeamByte = 13;   // s8: indexes into the context's team table
constexpr uint32_t kAiState = 24;                  // u8
constexpr uint32_t kAiPassKind = 28;               // s32
constexpr uint32_t kAiPassTarget = 36;             // s32: zero clears the state again at the end
constexpr uint32_t kAiInterceptTarget = 964;       // the record ai_track_intercept_point fills
constexpr uint32_t kAiBusy = 668;                  // u8
constexpr uint32_t kAiStateCopy = 825;             // u8

// The player and team records.
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerObject = 68;             // s16: index into the context's object table
constexpr uint32_t kPlayerFlag13 = 13;             // s8
constexpr uint32_t kTeamPassBlock = 192;           // u8: non-zero takes the second rule set
constexpr uint32_t kTeamKeyPlayer = 776;           // s32: index into the context's player table
constexpr uint32_t kTeamLevel = 784;               // u32

constexpr int32_t kNoPlayer = -2;
// Six saved registers, fr12, pr and 24 bytes of locals: the two intercept points (+0..+12).
constexpr uint32_t kFrameBytes = 56;
constexpr uint32_t kLocalOtherZ = 0, kLocalOtherX = 4, kLocalOwnZ = 8, kLocalOwnX = 12;

bool clock_kind_limited(uint32_t clock) {
    const int16_t kind = load<int16_t>(clock + kClockKind);
    return kind == 7 || kind == 8;
}

}  // namespace

// ai_update_pass_state(ai): with a pass kind requested, decides the AI's state:
//  * while the clock record (kind 7 or 8) is within a margin (12, 16 or 32 by its limit mode) of 360, or the AI
//    is busy (+668), the state is cleared - for kinds 7/8 only - and the clock's pending byte set;
//  * a pending clock byte first clears the pass state (player_clear_pass_state);
//  * the gate byte of the player's object record, 1, 2, 4 (or 3 with the pass record's first word clear), clears
//    the state;
//  * otherwise the pass kind picks a state, by one of two rule sets (the own team's +192 byte selects the second).
// For kind 4 under the second set the AI and the other team's key player each compute their intercept point of the
// event track; state 1 is taken when the other player is farther from his than this player is from his. At the
// end a zero pass target (+36) clears the state again.
void update_pass_state(uint32_t ai, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(kFrameBytes);
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);

    auto clear_state = [&] {
        store<uint8_t>(ai + kAiState, 0);
        store<uint8_t>(ai + kAiStateCopy, 0);
    };
    // The common end of every decision: no pass target clears what was just set.
    auto finish = [&] {
        if (load<int32_t>(ai + kAiPassTarget) == 0) clear_state();
    };
    auto set_state = [&](uint8_t state) {
        store<uint8_t>(ai + kAiState, state);
        finish();
    };
    auto clear_and_finish = [&] {
        clear_state();
        finish();
    };

    int32_t margin = 0;
    if (clock_kind_limited(load<uint32_t>(ctx + kCtxClock))) {
        if (load<int32_t>(load<uint32_t>(ctx + kCtxClock) + kClockLimitMode) == 0)
            margin = 12;
        else if (load<int32_t>(load<uint32_t>(ctx + kCtxClock) + kClockLimitMode) == 1)
            margin = 16;
        else
            margin = 32;
    }
    const uint32_t clock = load<uint32_t>(ctx + kCtxClock);
    const bool nearLimit = clock_kind_limited(clock) && !(kClockLimit - margin >= load<int32_t>(clock + kClockTime));
    if (nearLimit || load<uint8_t>(ai + kAiBusy) != 0) {
        if (clock_kind_limited(load<uint32_t>(ctx + kCtxClock))) {
            clear_state();
            store<uint8_t>(load<uint32_t>(ctx + kCtxClock) + kClockPending, 1);
        }
        return;
    }

    const uint32_t object = load<uint32_t>(load<uint32_t>(ctx + kCtxObjects) +
                                           4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerObject)));
    const uint8_t gate = load<uint8_t>(object + kObjectGate);
    const uint32_t ownTeam = load<uint32_t>(ctx + kCtxTeams + 4 * signed_index(load<int8_t>(ai + kAiTeamByte)));
    const uint32_t otherTeam = load<uint32_t>(ctx + kCtxTeams + 4 * signed_index(load<int8_t>(ai + kAiOtherTeamByte)));
    const uint32_t other = load<uint32_t>(ctx + kCtxPlayers + 4 * load<uint32_t>(otherTeam + kTeamKeyPlayer));
    const uint32_t otherAi = load<uint32_t>(other + kPlayerAi);

    const uint32_t pendingClock = load<uint32_t>(ctx + kCtxClock);
    if (load<uint8_t>(pendingClock + kClockPending) != 0) {
        call_game(kClearPassState, ai);
        store<uint8_t>(load<uint32_t>(ctx + kCtxClock) + kClockCleared, 1);
        store<uint8_t>(load<uint32_t>(ctx + kCtxClock) + kClockPending, 0);
    } else {
        store<uint8_t>(pendingClock + kClockCleared, 0);
    }

    if (gate == 1 || gate == 2) return clear_and_finish();
    if (gate == 3 && load<uint32_t>(load<uint32_t>(ctx + kCtxPassRecord) + kPassBlockGate) == 0)
        return clear_and_finish();
    if (gate == 4) return clear_and_finish();

    auto world_mode_one = [&] { return load<int8_t>(load<uint32_t>(ctx + kCtxWorld) + kWorldMode) == 1; };
    auto no_holder = [&] {
        return load<int32_t>(load<uint32_t>(ctx + kCtxMatchState) + kMatchHolder) == kNoPlayer;
    };

    const int32_t kind = load<int32_t>(ai + kAiPassKind);
    if (load<uint8_t>(ownTeam + kTeamPassBlock) == 0) {
        if (kind == 4) return set_state(1);
        if (kind == 2) return set_state(2);
        if (kind != 3) return clear_and_finish();
        if (load<uint32_t>(load<uint32_t>(ctx + kCtxPassRecord) + kPassBlock) == 0) return set_state(3);
        const uint8_t state = load<uint8_t>(ai + kAiState);
        if (state == 1 || state == 2) return clear_and_finish();
        return finish();
    }

    if (kind == 2) {
        if (world_mode_one() || no_holder()) return set_state(2);
        return clear_and_finish();
    }
    if (kind == 3) {
        if (load<uint32_t>(load<uint32_t>(ctx + kCtxPassRecord) + kPassBlock) != 0) return clear_and_finish();
        if (world_mode_one() || no_holder()) return set_state(3);
        return clear_and_finish();
    }
    if (kind != 4) return clear_and_finish();

    // Kind 4: who is nearer to his own intercept point of the event track.
    for (const uint32_t local : {kLocalOtherZ, kLocalOtherX, kLocalOwnZ, kLocalOwnX}) store<float>(frame[local], 0.0f);
    call_game(kTrackIntercept, ai + kAiInterceptTarget, player, frame[kLocalOwnX], frame[kLocalOwnZ]);
    call_game(kTrackIntercept, otherAi + kAiInterceptTarget, other, frame[kLocalOtherX], frame[kLocalOtherZ]);

    const uint32_t matchState = load<uint32_t>(ctx + kCtxMatchState);
    if (load<int32_t>(matchState + kMatchHolder) == kNoPlayer) {
        if (world_mode_one()) return set_state(1);
        if (load<int32_t>(matchState + kMatchMarked) == load<int32_t>(ai + kAiIndex)) return set_state(1);
        const uint32_t play = load<uint32_t>(ctx + kCtxPlayRecord);
        if (load<int8_t>(play + kPlayFirst) != kNoPlayer &&
            load<int8_t>(load<uint32_t>(ctx + kCtxPlayRecord) + kPlaySecond) == kNoPlayer) {
            const float ownZ = load<float>(frame[kLocalOwnZ]), ownX = load<float>(frame[kLocalOwnX]);
            const float ownDz = load<float>(player + kPlayerZ) - ownZ;
            const float ownDx = load<float>(player + kPlayerX) - ownX;
            const float own = planar_length_squared(ownDx, ownDz);
            const float otherZ = load<float>(frame[kLocalOtherZ]), otherX = load<float>(frame[kLocalOtherX]);
            const float otherDz = load<float>(other + kPlayerZ) - otherZ;
            const float otherDx = load<float>(other + kPlayerX) - otherX;
            if (planar_length_squared(otherDx, otherDz) > own) return set_state(1);
        }
    }

    // Otherwise state 4, for a player with flag +13 once the match counter reached 10 and either level is 4+.
    if (load<int8_t>(player + kPlayerFlag13) == 0) return clear_and_finish();
    if (load<int32_t>(load<uint32_t>(ctx + kCtxMatchState) + kMatchCounter) < kMinimumCounter) {
        return clear_and_finish();
    }
    if (load<uint32_t>(load<uint32_t>(ctx + kCtxMatchState) + kMatchLevel) >= kMinimumLevel ||
        load<uint32_t>(ownTeam + kTeamLevel) >= kMinimumLevel) {
        return set_state(4);
    }
    clear_and_finish();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E7248, ai_update_pass_state, game::player::update_pass_state)
