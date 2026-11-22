// The per-frame side choice of the pair record (the context's +0x08 record): which side the pair works for this
// frame, why (the reason code ai_set_pair_index stores) and the target ai_choose_slot_target picks for it, followed
// by the streak counters of that choice and the team statistics that depend on it.
#include "abi.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetPairIndex = 0x0C096A16;       // ai_set_pair_index(pairs, reason, side, code)
constexpr uint32_t kChooseSlotTarget = 0x0C096AA2;   // ai_choose_slot_target(pairs, side, code)
constexpr uint32_t kFindNearestMember = 0x0C0E1AA0;  // team_find_nearest_member(side, flag, x, z) -> player number
constexpr uint32_t kPickPreferred = 0x0C0E40D4;      // player_pick_preferred(first, second) -> player number
constexpr uint32_t kBandSample = 0x0C10068C;         // team_record_band_sample(team)
constexpr uint32_t kAccumulateStats = 0x0C1006C6;    // player_accumulate_stats(team)
constexpr uint32_t kPairSelectStep = 0x0C09628C;     // ai_pair_select_step(pairs)

constexpr uint32_t kNone = 0xFFFFFFFE;    // -2: no player / no entry
constexpr uint32_t kNoSide = 0xFFFFFFFF;  // -1: the side of "no player"

// Context words not in context.h.
constexpr uint32_t kCtxWorld = 0x04;       // pointer: the world record
constexpr uint32_t kCtxPairRecord = 0x08;  // pointer: the pair record (the record this code updates)
constexpr uint32_t kCtxCurrent = 0x10;     // pointer: record of the current players (+16 and +24 player numbers)
constexpr uint32_t kCtxSideEntries = 0x14;  // pointer: 44-byte entries, one per side and a third (index 2)

// The pair record.
constexpr uint32_t kPairMode = 0;          // word: 0..3, how this frame's side was chosen
constexpr uint32_t kPairCandidates = 8;    // two words, one per side
constexpr uint32_t kPairOverrides = 16;    // two words, one per side
constexpr uint32_t kPairPreferred = 24;    // word: the preferred of the two teams' nearest picks
constexpr uint32_t kPairSide = 28, kPairPreviousSide = 32;
constexpr uint32_t kPairOtherSide = 36, kPairPreviousOtherSide = 40;
constexpr uint32_t kPairLastIndex = 52;    // word: the index of the last change
constexpr uint32_t kPairIndexAge = 56;     // word: frames since kPairLastIndex changed
constexpr uint32_t kPairPlayerA = 60, kPairPlayerB = 76;  // words: player numbers
constexpr uint32_t kPairSelection = 80, kPairPreviousSelection = 84;
constexpr uint32_t kPairIndex = 88, kPairPreviousIndex = 92;  // written by ai_set_pair_index
constexpr uint32_t kPairSelectionStreak = 96, kPairIndexStreak = 100;
constexpr uint32_t kPairOtherIndex = 104;  // written by ai_set_pair_index: the complement of kPairIndex
constexpr uint32_t kPairPhase6Flag = 120, kPairPhase6Target = 124, kPairPhase6Code = 128;
constexpr uint32_t kPairForcedPlayer = 176;  // word: a player number that decides the side, or kNone
constexpr uint32_t kPairClaimB = 188, kPairClaimA = 192;  // words: player numbers or kNone
constexpr uint32_t kPairExtraCandidate = 204;  // word reset to kNone every frame
constexpr uint32_t kPairHoldFlag = 216;
constexpr uint32_t kPairPicked = 224;      // word: a player number or kNone

// A team record (context +0x4C + 4 * side).
constexpr uint32_t kTeamActive = 192;       // byte: 1 for the side the pair does not work for (see assign_sides)
constexpr uint32_t kTeamNearestPick = 812;  // word: the team's pick of its two nearest players
constexpr uint32_t kTeamPickedWord = 816;
constexpr uint32_t kTeamPhase2Frames = 912;
constexpr uint32_t kTeamStatsFlag = 916;
constexpr uint32_t kTeamStreak = 924, kTeamBestStreak = 928;

// A player record (context +0xC4 + 4 * number) and its AI record.
constexpr uint32_t kPlayerFlag13 = 13;    // s8
constexpr uint32_t kPlayerSide = 14;      // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kPlayerAi = 3328;      // pointer: the AI record
constexpr uint32_t kAiLinkA = 628, kAiLinkB = 632;  // pointers to records with a kind byte at +19
constexpr uint32_t kLinkKind = 19;
constexpr uint32_t kAiCode = 766;         // u8
constexpr uint32_t kAiObject = 768;       // u16: index into the context's object array
constexpr uint32_t kObjectCode = 17;      // u8

// The world record.
constexpr uint32_t kWorldMode = 0;           // s8; 2 is a special mode
constexpr uint32_t kWorldWord4 = 4;
constexpr uint32_t kWorldBall = 14488;       // pointer: the ball record (+20 float)
constexpr uint32_t kWorldOwner = 14504;      // word: number of the player that holds the ball, or kNone
constexpr uint32_t kWorldPreviousToucher = 14508;
constexpr uint32_t kWorldLastSide = 14516;   // word: a side
constexpr uint32_t kWorldOwnerKnown = 14520;
constexpr uint32_t kWorldHolder = 14528;     // word: a player number
constexpr uint32_t kWorldKickTaker = 14700;  // word: kNone for none
constexpr uint32_t kWorldKickFlag = 14733;   // s8
constexpr uint32_t kWorldOutState = 14756;   // word: kNone while the ball is in play
constexpr uint32_t kWorldPlayRecord = 15496;  // pointer: record with u8 +16 (play phase) and u8 +19
constexpr uint32_t kPlayPhase = 16, kPlayKind = 19;
constexpr uint32_t kBallValue20 = 20;        // float of the ball record

// The control record (context +0x18).
constexpr uint32_t kControlQueue = 0;     // pointer: record with a code at +792 and a player number at +796
constexpr uint32_t kControlSide = 8;      // u8
constexpr uint32_t kControlEvent = 10;    // s8: non-zero while a set piece is being taken
constexpr uint32_t kControlX = 28, kControlZ = 32;  // floats
constexpr uint32_t kQueueCode = 792, kQueuePlayer = 796;

// The options record (context +0x0C).
constexpr uint32_t kOptionsFlag10 = 10, kOptionsLevelA = 50, kOptionsLevelB = 86;  // s8

// An entry of the side entries record.
constexpr uint32_t kSideEntrySize = 44, kEntryPlayer = 38, kEntryWord39 = 39;  // s8 fields
constexpr uint32_t kThirdEntry = 2 * kSideEntrySize;

// Match clock modes (context +0x34, s16 at +16).
constexpr uint32_t kClockMode = 16;

// Action codes handed to ai_set_pair_index / ai_choose_slot_target (23..27 have their own rules).
constexpr uint32_t kCode23 = 23, kCode24 = 24, kCode25 = 25, kCode26 = 26, kCode27 = 27;

const float kBallThreshold = 0x1.199998p+0f;  // 1.0999999 (0x3F8CCCCC)

// Sets the side of the pair (+28) and the other side (+36), and marks the other side's team as the active one.
void assign_sides(uint32_t pairs, uint32_t side, ContextPointer context) {
    store<uint32_t>(pairs + kPairSide, side);
    store<uint32_t>(pairs + kPairOtherSide, (side + 1) & 1);
    auto team = [&](uint32_t index) { return load<uint32_t>(context.address + kCtxTeams + 4 * index); };
    store<uint8_t>(team(load<uint32_t>(pairs + kPairSide)) + kTeamActive, 0);
    store<uint8_t>(team(load<uint32_t>(pairs + kPairOtherSide)) + kTeamActive, 1);
}

// The body of ai_pair_select_step up to its shared tail: returns the side to assign.
uint32_t select_side(uint32_t pairs, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 92;  // r8-r13, pr, macl and 60 bytes of locals
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    auto player = [&](uint32_t number) { return load<uint32_t>(ctx + kCtxPlayers + 4 * number); };
    auto side_of = [&](uint32_t number) {
        return static_cast<uint32_t>(load<int8_t>(player(number) + kPlayerSide));
    };
    auto side_or_none = [&](uint32_t number) { return number == kNone ? kNoSide : side_of(number); };
    auto team = [&](uint32_t side) { return load<uint32_t>(ctx + kCtxTeams + 4 * side); };
    auto world = [&] { return context_word(context, kCtxWorld); };
    auto clock_mode = [&] {
        return static_cast<int32_t>(load<int16_t>(context_word(context, kCtxClock) + kClockMode));
    };
    auto control_event = [&] { return load<int8_t>(context_word(context, kCtxControlRecord) + kControlEvent); };
    auto set_pair = [&](uint32_t reason, uint32_t side, uint32_t code) {
        call_game<void>(kSetPairIndex, pairs, reason, side, code);
    };
    auto choose_target = [&](uint32_t code) {
        call_game<void>(kChooseSlotTarget, pairs, load<uint32_t>(pairs + kPairOtherIndex), code);
    };

    for (uint32_t side = 0; side < 2; ++side) {
        store<uint32_t>(pairs + kPairCandidates + 4 * side, kNone);
        store<uint32_t>(pairs + kPairOverrides + 4 * side, kNone);
    }
    store<uint32_t>(pairs + kPairExtraCandidate, kNone);

    // Clock modes that fix the side outright end the step early (with the shared tail).
    const int32_t mode = clock_mode();
    if (mode == 23) {
        store<uint32_t>(pairs + kPairMode, 2);
    } else {
        if (mode == 20 || mode == 14 || mode == 16 || mode == 17) {
            store<uint32_t>(pairs + kPairMode, 1);
            const uint32_t options = context_word(context, kCtxOptions);
            // An unsigned compare of the sign-extended bytes, as in the original.
            const uint32_t side = static_cast<uint32_t>(load<int8_t>(options + kOptionsLevelA)) >
                                          static_cast<uint32_t>(load<int8_t>(options + kOptionsLevelB))
                                      ? 0
                                      : 1;
            set_pair(0, side, kCode23);
            choose_target(kCode23);
            return side;
        }
        if (load<uint32_t>(pairs + kPairForcedPlayer) != kNone) {
            store<uint32_t>(pairs + kPairMode, 3);
            const uint32_t side = side_of(load<uint32_t>(pairs + kPairForcedPlayer));
            set_pair(0, side, load<uint32_t>(pairs + kPairForcedPlayer));
            choose_target(kCode23);
            return side;
        }
        const int32_t modeAgain = clock_mode();
        if (modeAgain == 19) {
            store<uint32_t>(pairs + kPairMode, 2);
            const uint32_t side = load<int8_t>(context_word(context, kCtxOptions) + kOptionsFlag10) == 0 ? 1 : 0;
            set_pair(0, side, kCode23);
            choose_target(kCode23);
            return side;
        }
        if (modeAgain == 6) {
            store<uint32_t>(pairs + kPairMode, 0);
            const uint32_t side = load<uint32_t>(pairs + kPairPhase6Flag) == 0 ? 1 : 0;
            set_pair(0, side, load<uint32_t>(pairs + kPairPhase6Code));
            choose_target(load<uint32_t>(pairs + kPairPhase6Target));
            return side;
        }
        store<uint32_t>(pairs + kPairMode, control_event() != 0 ? 2 : 0);
    }

    store<uint32_t>(pairs + kPairPreviousSelection, load<uint32_t>(pairs + kPairSelection));
    store<uint32_t>(pairs + kPairPreviousIndex, load<uint32_t>(pairs + kPairIndex));
    store<uint32_t>(pairs + kPairPreviousSide, load<uint32_t>(pairs + kPairSide));
    store<uint32_t>(pairs + kPairPreviousOtherSide, load<uint32_t>(pairs + kPairOtherSide));

    // Everything the choice below looks at, gathered first (in the original's order: some of it needs a call).
    const uint32_t worldRecord = world();
    const uint32_t owner = load<uint32_t>(worldRecord + kWorldOwner);
    const uint32_t lastSide = load<uint32_t>(worldRecord + kWorldLastSide);
    const uint32_t picked = load<uint32_t>(pairs + kPairPicked);
    const uint32_t pickedSide = side_or_none(picked);
    const uint32_t pickedCode =
        picked == kNone ? kNoSide : load<uint8_t>(load<uint32_t>(player(picked) + kPlayerAi) + kAiCode);
    const uint32_t preferred = picked == kNone ? load<uint32_t>(pairs + kPairPreferred)
                                               : call_game<uint32_t>(kPickPreferred, picked,
                                                                     load<uint32_t>(pairs + kPairPreferred));
    const uint32_t preferredSide = side_of(preferred);  // no kNone test here in the original
    const uint32_t current = context_word(context, kCtxCurrent);
    const uint32_t currentB = load<uint32_t>(current + 24);
    const uint32_t currentBSide = side_or_none(currentB);
    const uint32_t currentA = load<uint32_t>(current + 16);
    const uint32_t currentASide = side_or_none(currentA);
    const uint32_t currentAAi = currentA == kNone ? 0 : load<uint32_t>(player(currentA) + kPlayerAi);
    const uint32_t thirdEntry = context_word(context, kCtxSideEntries) + kThirdEntry;
    const uint32_t entryPlayer = static_cast<uint32_t>(load<int8_t>(thirdEntry + kEntryPlayer));
    const uint32_t entryWord39 = static_cast<uint32_t>(load<int8_t>(thirdEntry + kEntryWord39));
    const uint32_t entryPlayerSide = side_or_none(entryPlayer);
    const uint32_t playerA = load<uint32_t>(pairs + kPairPlayerA);
    const uint32_t playerASide = side_or_none(playerA);
    const uint32_t playerB = load<uint32_t>(pairs + kPairPlayerB);
    const uint32_t playerBSide = side_or_none(playerB);
    uint32_t ownerCode = kNoSide;        // u8 +766 of the owner's AI record
    uint32_t ownerObjectCode = kNoSide;  // u8 +17 of the object the owner's AI record names
    if (owner != kNone) {
        const uint32_t ai = load<uint32_t>(player(owner) + kPlayerAi);
        ownerCode = load<uint8_t>(ai + kAiCode);
        const uint32_t object = load<uint32_t>(context_word(context, kCtxObjects) + 4 * load<uint16_t>(ai + kAiObject));
        ownerObjectCode = load<uint8_t>(object + kObjectCode);
    }

    if (control_event() != 0) {
        // A set piece: the side of the control record, then the member of the other index's team nearest to the
        // queued player (or to the control record's point when none is queued).
        const uint32_t control = context_word(context, kCtxControlRecord);
        const uint32_t queue = load<uint32_t>(control + kControlQueue);
        set_pair(0, load<uint8_t>(control + kControlSide), load<uint32_t>(queue + kQueueCode));
        float x, z;
        if (load<uint32_t>(queue + kQueuePlayer) != kNone) {
            const uint32_t queued = player(load<uint32_t>(queue + kQueuePlayer));
            x = load<float>(queued + kPlayerX);
            z = load<float>(queued + kPlayerZ);
        } else {
            const uint32_t point = context_word(context, kCtxControlRecord);
            x = load<float>(point + kControlX);
            z = load<float>(point + kControlZ);
        }
        const uint32_t nearest =
            call_game<uint32_t>(kFindNearestMember, load<uint32_t>(pairs + kPairOtherIndex), 1u, x, z);
        call_game<void>(kChooseSlotTarget, pairs, load<uint32_t>(pairs + kPairOtherIndex), nearest);
    } else {
        // Open play: the first rule that applies sets the reason code, the side and the code to aim for.
        if (load<int8_t>(world() + kWorldMode) == 2 && owner != kNone &&
            load<int8_t>(player(owner) + kPlayerFlag13) == 0) {
            set_pair(10, lastSide, kCode24);
        } else if (ownerCode == 15 || ownerCode == 16) {
            set_pair(0, lastSide, load<uint32_t>(world() + kWorldWord4) == 2 ? kCode24 : kCode23);
        } else if (ownerCode == 17 || (ownerCode == 1 && ownerObjectCode == 17) ||
                   (load<uint32_t>(world() + kWorldHolder) != owner &&
                    (ownerCode == 9 || (ownerObjectCode == 9 && ownerCode == 1)))) {
            set_pair(4, lastSide, kCode24);
        } else {
            const uint32_t pairRecord = context_word(context, kCtxPairRecord);
            auto claim_a = [&] { return load<uint32_t>(context_word(context, kCtxPairRecord) + kPairClaimA); };
            if (load<uint32_t>(pairRecord + kPairClaimA) != kNone &&
                load<uint32_t>(pairRecord + kPairClaimB) != kNone) {
                const uint32_t claimB = load<uint32_t>(context_word(context, kCtxPairRecord) + kPairClaimB);
                if (claimB == playerA) {
                    set_pair(3, playerASide, playerA);
                } else {
                    set_pair(1, side_of(claimB), claimB);
                }
            } else if (playerA != kNone && playerA != claim_a()) {
                set_pair(3, playerASide, playerA);
            } else if (picked != kNone && picked == playerB && playerB != claim_a()) {
                set_pair(2, playerBSide, playerB);
            } else if (picked != kNone && pickedCode == 8 && pickedCode != claim_a()) {
                set_pair(2, pickedSide, picked);
            } else if (ownerCode == 9 && ownerCode != claim_a()) {
                set_pair(2, lastSide, kCode24);
            } else if (currentA != kNone && currentA == picked &&
                       (load<uint8_t>(load<uint32_t>(currentAAi + kAiLinkB) + kLinkKind) == 3 ||
                        load<uint8_t>(load<uint32_t>(currentAAi + kAiLinkA) + kLinkKind) == 3)) {
                set_pair(8, currentASide, currentA);
            } else if (picked != kNone &&
                       static_cast<uint32_t>(load<int8_t>(multiply_32(kSideEntrySize, pickedSide) +
                                                          context_word(context, kCtxSideEntries) + kEntryPlayer)) ==
                           picked) {
                const uint32_t entry = context_word(context, kCtxSideEntries) + multiply_32(kSideEntrySize, pickedSide);
                set_pair(5, pickedSide, static_cast<uint32_t>(load<int8_t>(entry + kEntryPlayer)));
            } else if (currentB == owner &&
                       load<uint8_t>(load<uint32_t>(world() + kWorldPlayRecord) + kPlayKind) == 3 &&
                       load<uint32_t>(world() + kWorldKickTaker) != kNone &&
                       load<int8_t>(world() + kWorldKickFlag) == 1 &&
                       load<float>(load<uint32_t>(world() + kWorldBall) + kBallValue20) > kBallThreshold) {
                set_pair(9, currentBSide, kCode23);
            } else if (entryPlayer != kNone && load<uint32_t>(pairs + kPairHoldFlag) != 0) {
                set_pair(7, entryPlayerSide, kCode27);
            } else if (entryPlayer != kNone && entryWord39 != kNone) {
                set_pair(6, entryPlayerSide, kCode25);
            } else if (entryPlayer != kNone) {
                set_pair(7, entryPlayerSide, kCode26);
            } else {
                set_pair(0, preferredSide, kCode23);
            }
        }
        choose_target(kCode23);
    }

    // Streaks: frames the selection has stayed the ball owner (or the team's picked word), and frames the index has
    // stayed the same; kPairIndexAge restarts when the index changes and is allowed to.
    const uint32_t selection = load<uint32_t>(pairs + kPairSelection);
    if (selection == load<uint32_t>(pairs + kPairPreviousSelection) &&
        (selection == load<uint32_t>(world() + kWorldOwner) ||
         selection == load<uint32_t>(team(load<uint32_t>(pairs + kPairIndex)) + kTeamPickedWord))) {
        store<uint32_t>(pairs + kPairSelectionStreak, load<uint32_t>(pairs + kPairSelectionStreak) + 1);
    } else {
        store<uint32_t>(pairs + kPairSelectionStreak, 0);
    }
    if (load<uint32_t>(pairs + kPairIndex) == load<uint32_t>(pairs + kPairPreviousIndex)) {
        store<uint32_t>(pairs + kPairIndexStreak, load<uint32_t>(pairs + kPairIndexStreak) + 1);
    } else {
        store<uint32_t>(pairs + kPairIndexStreak, 0);
    }
    bool restartAge = false;
    if (load<uint32_t>(pairs + kPairLastIndex) != load<uint32_t>(pairs + kPairIndex)) {
        restartAge = control_event() != 0 || static_cast<int32_t>(load<uint32_t>(pairs + kPairIndexStreak)) >= 1 ||
                     (load<int8_t>(world() + kWorldMode) == 2 && owner != kNone &&
                      load<int8_t>(player(owner) + kPlayerFlag13) == 0);
    }
    if (restartAge) {
        store<uint32_t>(pairs + kPairIndexAge, 0);
        store<uint32_t>(pairs + kPairLastIndex, load<uint32_t>(pairs + kPairIndex));
    } else {
        store<uint32_t>(pairs + kPairIndexAge, load<uint32_t>(pairs + kPairIndexAge) + 1);
    }

    // Team statistics.
    if (clock_mode() == 2 && load<int8_t>(world() + kWorldMode) != 2 && control_event() == 0) {
        const uint32_t indexTeam = team(load<uint32_t>(pairs + kPairIndex));
        store<uint32_t>(indexTeam + kTeamPhase2Frames, load<uint32_t>(indexTeam + kTeamPhase2Frames) + 1);
    }
    if (load<uint32_t>(pairs + kPairIndex) != load<uint32_t>(pairs + kPairPreviousIndex)) {
        const uint32_t previousTeam = team(load<uint32_t>(pairs + kPairPreviousIndex));
        if (static_cast<int32_t>(load<uint32_t>(previousTeam + kTeamStreak)) >
            static_cast<int32_t>(load<uint32_t>(previousTeam + kTeamBestStreak))) {
            store<uint32_t>(previousTeam + kTeamBestStreak, load<uint32_t>(previousTeam + kTeamStreak));
        }
        store<uint32_t>(previousTeam + kTeamStreak, 0);
    } else {
        const uint32_t worldNow = world();
        if (load<uint32_t>(worldNow + kWorldOwnerKnown) == 1 &&
            load<uint32_t>(worldNow + kWorldOwner) != load<uint32_t>(worldNow + kWorldHolder)) {
            const uint32_t indexTeam = team(load<uint32_t>(pairs + kPairIndex));
            store<uint32_t>(indexTeam + kTeamStreak, load<uint32_t>(indexTeam + kTeamStreak) + 1);
        }
    }
    const uint32_t worldNow = world();
    if (load<uint32_t>(worldNow + kWorldOwnerKnown) == 1 || load<uint32_t>(worldNow + kWorldOutState) != kNone) {
        if (load<uint32_t>(team(side_of(load<uint32_t>(world() + kWorldPreviousToucher))) + kTeamStatsFlag) != 0) {
            call_game<void>(kAccumulateStats, team(side_of(load<uint32_t>(world() + kWorldPreviousToucher))));
        }
        const uint32_t worldAgain = world();
        if (load<uint32_t>(worldAgain + kWorldOutState) == kNone &&
            load<uint8_t>(load<uint32_t>(worldAgain + kWorldPlayRecord) + kPlayPhase) == 3 &&
            load<int8_t>(worldAgain + kWorldMode) != 2) {
            call_game<void>(kBandSample, team(load<uint32_t>(world() + kWorldLastSide)));
        }
    }
    return load<uint32_t>(pairs + kPairIndex);
}

}  // namespace

// ai_pair_select_step(pairs): chooses this frame's side of the pair record (+28, the other side +36, the team
// records' active bytes) and the slot target for it. Clock modes 14, 16, 17, 19 and 20, a forced player (+176) and
// mode 6 decide the side directly; otherwise a set piece takes the control record's side, and open play goes through
// a list of rules on the ball owner, the claims (+188/+192), the picked player (+224) and the side entries. The game
// meaning of most reason and action codes is not known.
void pair_select_step(uint32_t pairs, ContextPointer context) {
    assign_sides(pairs, select_side(pairs, context), context);
}

// ai_pair_step_entry(pairs): stores the preferred of the two teams' nearest picks at +24, then runs
// ai_pair_select_step (the original branches to it after popping its own frame).
void pair_step_entry(uint32_t pairs, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 20;  // r8, pr and 12 bytes of locals
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t first = load<uint32_t>(context.address + kCtxTeams);
        const uint32_t second = load<uint32_t>(context.address + kCtxTeams + 4);
        const uint32_t preferred = call_game<uint32_t>(kPickPreferred, load<uint32_t>(first + kTeamNearestPick),
                                                       load<uint32_t>(second + kTeamNearestPick));
        store<uint32_t>(pairs + kPairPreferred, preferred);
    }
    tail_call_game<void>(kPairSelectStep, pairs);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0961E6, ai_pair_step_entry, game::player::pair_step_entry)
VS2_GAME_FUNCTION(0x0C09628C, ai_pair_select_step, game::player::pair_select_step)
