// The group stage of a tournament as the game handles it away from the pitch: a record of eight groups of four
// teams, drawn at random, and a simulated result for matches that are not played.
//
// The group record (layout read off the code below and off team_advance_pair_cursor):
//   +0  (s8)  group whose matches are next, 0..7
//   +1  (s8)  round, 0..2; every group plays two matches per round
//   +2  (s8)  match within the round, 0..1
//   +15       32 two-byte cells {mark, team code}, four consecutive cells per group
//   +111      18 bytes per group: a three-byte result {goals for, goals against, outcome} for each of its six matches
// The table at 0C192D14 lists, per (round, match), the two positions in the group that meet: (0,1) (2,3), (0,2)
// (1,3), (0,3) (1,2) - a round robin. A cell's mark is the character 'p' or something else; a group is simulated
// only when all four of its cells carry 'p' (apparently the teams no human controls, but that is not established).
#include <cmath>
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kRandomFloat = 0x0C10AA1C;     // rand_float_abs(): a float in [0, 1]
constexpr uint32_t kRandomNext = 0x0C027580;      // rand_next(): 15-bit value
constexpr uint32_t kRandomSeed = 0x0C0275C0;      // rand_seed(seed)
constexpr uint32_t kModeSettingA = 0x0C1130EE;    // match_mode_setting_a() -> u8
constexpr uint32_t kModeSettingC = 0x0C1131AE;    // match_mode_setting_c() -> u8
constexpr uint32_t kSimulateMatch = 0x0C085368;   // group_simulate_match(first, second, result, other result)
constexpr uint32_t kSetUpMatch = 0x0C0855FA;      // match_set_up_sides(first cell, second cell, swap flag, mode byte)
constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;  // match_init_slot_record(side)
constexpr uint32_t kClearListedFlags = 0x0C085A70;  // player_clear_listed_flags(): clears +14 of the 22 players

constexpr uint32_t kStrengths = 0x0C17B228;       // float per team code
constexpr uint32_t kCompetitionRecord = 0x0C2E4B74;  // u32: address of the competition record
constexpr uint32_t kCompetitionRules = 161;       // u8 of the competition record: set to 1 by a simulation
constexpr uint32_t kMatchPairs = 0x0C192D14;      // s8 pairs {first, second} per (round, match)

constexpr uint32_t kContextClock = 0x34;          // context word: the match state record
constexpr uint32_t kContextOptions = 0x0C;        // context word: the match options record
constexpr uint32_t kOptionsByte11 = 11;           // options: u8 cleared before a group match is set up
constexpr uint32_t kContextPlayers = 108;         // context: 22 player pointers, two elevens
constexpr uint32_t kPlayerByte14 = 14;            // player: u8 taken from the team's 10-byte block
constexpr uint32_t kSeedOffset = 44;              // match state: s32 that seeds the draw

// Group record fields.
constexpr uint32_t kNextGroup = 0;   // s8
constexpr uint32_t kRound = 1;       // s8
constexpr uint32_t kMatch = 2;       // s8
constexpr uint32_t kCells = 15;      // {mark, team code} per cell
constexpr uint32_t kSidesSwapped = 4;  // u8: non-zero when the first team plays as the second side
constexpr uint32_t kMatchMode = 5;   // s8: handed to the match set-up
constexpr uint32_t kResults = 111;   // three bytes per match
constexpr uint32_t kTeamBlocks = 512;  // ten bytes per cell, one per outfield player
constexpr int32_t kOutfieldPlayers = 10, kElevenSize = 11;
constexpr uint32_t kCellSize = 2, kCellTeam = 1;
constexpr int32_t kCellCount = 32, kGroupSize = 4, kGroupCount = 8, kRoundCount = 3, kMatchesPerRound = 2;
constexpr int32_t kResultSize = 3, kGroupResultsSize = 18;
constexpr int8_t kSimulatedMark = 'p';

// A three-byte match result.
constexpr uint32_t kGoalsFor = 0, kGoalsAgainst = 1, kOutcome = 2;
constexpr uint8_t kOutcomeWin = 1, kOutcomeLoss = 2, kOutcomeDraw = 3;
constexpr uint8_t kOutcomeLevelWin = 4, kOutcomeLevelLoss = 5;    // a draw settled for one side
constexpr uint8_t kOutcomeMarginWin = 6, kOutcomeMarginLoss = 7;  // a one-goal win, sometimes recoded

constexpr int32_t kStrengthTableSize = 38;               // codes from here on draw a random strength
constexpr float kRandomStrengthScale = 0x1.999998p-1f;   // 0.8 (0x3F4CCCCC)
constexpr float kGoalScale = 5.0f;
constexpr float kStrengthSpread = 0.65f;                 // 0x3F266666
constexpr float kDrawChance = 0x1.333332p-2f;            // 0.3 (0x3E999999): also the recoding chance
constexpr float kNoGoalLimit = 0x1.ad7f28p-24f;          // 1e-7 (0x33D6BF94)
constexpr float kHalf = 0.5f;
constexpr uint8_t kAlwaysSettle = 4;                     // setting value: a draw is always settled
constexpr uint8_t kNoDraws = 4;                          // setting value: no draws at all

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

float random_float() { return call_game<float>(kRandomFloat); }

uint32_t setting(uint32_t function) { return call_game<uint32_t>(function) & 0xFF; }

// The strength of a team code: from the table, or a random one past its end.
float team_strength(int32_t team) {
    if (team >= kStrengthTableSize) return random_float() * kRandomStrengthScale;
    return load<float>(kStrengths + static_cast<uint32_t>(4 * team));
}

// The 16-bit compares the original makes on its goal counts.
int16_t low16(uint32_t value) { return static_cast<int16_t>(value); }

// Remainder of a division by 32 with the sign of the dividend, as the original computes it inline.
uint32_t signed_mod32(uint32_t value) {
    if (static_cast<int32_t>(value) >= 0) return value & 31;
    return 0u - ((0u - value) & 31);
}

// The score of a decided match, from the strength advantage of the winner. Both counts come from separate random
// draws; the winner scores at least one, the loser at least one fewer than the winner and never below zero (all
// compared on 16 bits). `margin` is the second draw, also at least one.
struct DecidedScore {
    uint32_t winner;
    uint32_t loser;
    uint32_t margin;
};

DecidedScore decided_score(float advantage) {
    const float scaled = advantage / kStrengthSpread;
    uint32_t winner = op_ftrc(scaled * random_float() * kGoalScale);
    if (!(low16(winner) >= 1)) winner = 1;
    uint32_t margin = op_ftrc(scaled * random_float() * kGoalScale);
    if (!(low16(margin) >= 1)) margin = 1;
    uint32_t loser = winner - margin;
    if (!(low16(loser) >= 0)) loser = 0;
    if (!(low16(winner) > low16(loser))) loser = winner - 1;
    return {winner, loser, margin};
}

// A one-goal margin may be recoded when match setting C is non-zero (a 30% chance).
bool recode_margin_win(uint32_t margin) {
    if (low16(margin) != 1) return false;
    if (setting(kModeSettingC) == 0) return false;
    return kDrawChance > random_float();
}

}  // namespace

// group_simulate_match @0C085368: simulates a match between team codes `first` and `second` and writes the result from each
// side's point of view to `firstResult` and `secondResult`. It also sets the competition record's byte +161.
// Unless match setting C is 4 a draw comes first, with a chance of 0.3 less 0.3 per 0.65 of strength difference:
// both sides then score the same (0 when a draw of 5 * random is below 1e-7, else sqrt(5 * random)), and the draw is
// settled for one side when setting A is 4, or - when it is non-zero - half the time. Otherwise each side's squared
// strength times a random value decides the winner, and decided_score the goals.
void simulate_match(uint32_t first, uint32_t second, uint32_t firstResult, uint32_t secondResult) {
    // Five saved registers, fr12..fr15, pr and a byte local.
    const GuestFrame frame(44);
    const float firstStrength = team_strength(static_cast<int8_t>(first));
    const float secondStrength = team_strength(static_cast<int8_t>(second));
    store<uint8_t>(load<uint32_t>(kCompetitionRecord) + kCompetitionRules, 1);

    if (setting(kModeSettingC) != kNoDraws) {
        const float draw = random_float();
        if (-(std::fabs(firstStrength - secondStrength) / kStrengthSpread * kDrawChance) + kDrawChance > draw) {
            float level;
            if (kNoGoalLimit > random_float() * kGoalScale) {
                level = 0.0f;
            } else {
                level = std::sqrt(random_float() * kGoalScale);
            }
            const uint8_t goals = static_cast<uint8_t>(op_ftrc(level));

            bool settle;
            if (setting(kModeSettingA) == kAlwaysSettle) {
                settle = true;
            } else if (setting(kModeSettingA) == 0) {
                settle = false;
            } else {
                settle = kHalf > random_float();
            }
            if (!settle) {
                store<uint8_t>(secondResult + kOutcome, kOutcomeDraw);
                store<uint8_t>(firstResult + kOutcome, kOutcomeDraw);
            } else if (kHalf > random_float()) {
                store<uint8_t>(firstResult + kOutcome, kOutcomeLevelWin);
                store<uint8_t>(secondResult + kOutcome, kOutcomeLevelLoss);
            } else {
                store<uint8_t>(secondResult + kOutcome, kOutcomeLevelWin);
                store<uint8_t>(firstResult + kOutcome, kOutcomeLevelLoss);
            }
            store<uint8_t>(secondResult + kGoalsAgainst, goals);
            store<uint8_t>(secondResult + kGoalsFor, goals);
            store<uint8_t>(firstResult + kGoalsAgainst, goals);
            store<uint8_t>(firstResult + kGoalsFor, goals);
            return;
        }
    }

    // The squared strengths are kept pushed across the random draws, as the original does.
    const float firstSquare = firstStrength * firstStrength;
    float firstChance;
    {
        const PushedWords pushed{float_bits(firstSquare)};
        firstChance = firstSquare * random_float();
    }
    const float secondSquare = secondStrength * secondStrength;
    float secondChance;
    {
        const PushedWords pushed{float_bits(firstChance), float_bits(secondSquare)};
        secondChance = secondSquare * random_float();
    }

    if (firstChance > secondChance) {
        store<uint8_t>(firstResult + kOutcome, kOutcomeWin);
        store<uint8_t>(secondResult + kOutcome, kOutcomeLoss);
        const DecidedScore score = decided_score(firstStrength - secondStrength);
        store<uint8_t>(firstResult + kGoalsFor, static_cast<uint8_t>(score.winner));
        store<uint8_t>(firstResult + kGoalsAgainst, static_cast<uint8_t>(score.loser));
        store<uint8_t>(secondResult + kGoalsFor, static_cast<uint8_t>(score.loser));
        store<uint8_t>(secondResult + kGoalsAgainst, static_cast<uint8_t>(score.winner));
        if (recode_margin_win(score.margin)) {
            store<uint8_t>(firstResult + kOutcome, kOutcomeMarginWin);
            store<uint8_t>(secondResult + kOutcome, kOutcomeMarginLoss);
        }
    } else {
        store<uint8_t>(firstResult + kOutcome, kOutcomeLoss);
        store<uint8_t>(secondResult + kOutcome, kOutcomeWin);
        const DecidedScore score = decided_score(secondStrength - firstStrength);
        store<uint8_t>(firstResult + kGoalsFor, static_cast<uint8_t>(score.loser));
        store<uint8_t>(firstResult + kGoalsAgainst, static_cast<uint8_t>(score.winner));
        store<uint8_t>(secondResult + kGoalsFor, static_cast<uint8_t>(score.winner));
        store<uint8_t>(secondResult + kGoalsAgainst, static_cast<uint8_t>(score.loser));
        if (recode_margin_win(score.margin)) {
            store<uint8_t>(secondResult + kOutcome, kOutcomeMarginWin);
            store<uint8_t>(firstResult + kOutcome, kOutcomeMarginLoss);
        }
    }
}

// group_draw @0C089506: the draw. Seeds the random generator from the match state, copies the 32 cells from
// `source` into the group record and swaps every cell with a random one ((random + position) mod 32), so the teams
// fall into random groups.
void draw_groups(uint32_t record, uint32_t source, ContextPointer context) {
    // Four saved registers and pr.
    const GuestFrame frame(20);
    call_game<void>(kRandomSeed, load<uint32_t>(load<uint32_t>(context.address + kContextClock) + kSeedOffset));
    const uint32_t cells = record + kCells;
    for (int32_t cell = 0; cell < kCellCount; ++cell) {
        const uint32_t to = cells + kCellSize * static_cast<uint32_t>(cell);
        const uint32_t from = source + kCellSize * static_cast<uint32_t>(cell);
        store<int8_t>(to + 1, load<int8_t>(from + 1));
        store<int8_t>(to, load<int8_t>(from));
    }
    for (int32_t position = 0; position < kCellCount; ++position) {
        const uint32_t draw = signed_mod32(call_game<uint32_t>(kRandomNext));
        const uint32_t pick = signed_mod32(draw + static_cast<uint32_t>(position));
        const uint32_t here = cells + kCellSize * static_cast<uint32_t>(position);
        const uint32_t there = cells + kCellSize * pick;
        const int8_t thereMark = load<int8_t>(there);
        const int8_t hereMark = load<int8_t>(here);
        const int8_t hereTeam = load<int8_t>(here + 1);
        store<int8_t>(here, thereMark);
        store<int8_t>(here + 1, load<int8_t>(there + 1));
        store<int8_t>(there, hereMark);
        store<int8_t>(there + 1, hereTeam);
    }
}

// group_simulate_marked @0C0895D2: plays out the group matches ahead of the record's position for as long as the next group
// has the mark 'p' on all four cells: both matches of the round (from the record's match index on) are simulated -
// only the first team's result is kept - and the position moves to the next group, wrapping to the next round after
// the eighth. It stops at the first group with an unmarked cell or after the last round.
void simulate_marked_groups(uint32_t record) {
    // Six saved registers, pr and three local words; the second team's result goes to the third one.
    const GuestFrame frame(40);
    constexpr uint32_t kScratchResult = 8;
    bool allMarked = true;
    while (allMarked && load<int8_t>(record + kRound) < kRoundCount) {
        for (int32_t member = 0; member < kGroupSize; ++member) {
            const int32_t cell = load<int8_t>(record + kNextGroup) * kGroupSize + member;
            if (load<int8_t>(record + kCells + static_cast<uint32_t>(kCellSize * cell)) != kSimulatedMark) {
                allMarked = false;
            }
        }
        if (!allMarked) return;

        for (int32_t step = 0; step < kMatchesPerRound; ++step) {
            const int32_t group = load<int8_t>(record + kNextGroup);
            const int32_t match =
                load<int8_t>(record + kRound) * kMatchesPerRound + load<int8_t>(record + kMatch) + step;
            const uint32_t pair = kMatchPairs + static_cast<uint32_t>(2 * match);
            const int32_t firstCell = load<int8_t>(pair) + group * kGroupSize;
            const int32_t secondCell = group * kGroupSize + load<int8_t>(pair + 1);
            const uint32_t result =
                record + kResults + static_cast<uint32_t>(group * kGroupResultsSize + match * kResultSize);
            const int32_t secondTeam =
                load<int8_t>(record + kCells + static_cast<uint32_t>(kCellSize * secondCell) + kCellTeam);
            const int32_t firstTeam =
                load<int8_t>(record + kCells + static_cast<uint32_t>(kCellSize * firstCell) + kCellTeam);
            call_game<void>(kSimulateMatch, static_cast<uint32_t>(firstTeam), static_cast<uint32_t>(secondTeam), result,
                            frame[kScratchResult]);
        }

        store<int8_t>(record + kNextGroup, static_cast<int8_t>(load<int8_t>(record + kNextGroup) + 1));
        if (load<int8_t>(record + kNextGroup) >= kGroupCount) {
            store<int8_t>(record + kNextGroup, 0);
            store<int8_t>(record + kRound, static_cast<int8_t>(load<int8_t>(record + kRound) + 1));
        }
    }
}

// group_prepare_match @0C08AE74: prepares the group record's next match for play: resets both sides' slot records, clears
// the options byte +11, sets the match up between the two teams' cells (sub_0c0855fa, which also decides whether
// the sides are swapped), clears the players' byte +14 and then gives each of the ten outfield players of both
// elevens (entries 1..10 and 12..21 of the context's player list) the byte of its team's block at +512 - the first
// team's to the first eleven, or to the second when the sides are swapped (re-read for every player).
void prepare_group_match(uint32_t record, ContextPointer context) {
    // Four saved registers, pr and a local word.
    const GuestFrame frame(24);
    const int32_t group = load<int8_t>(record + kNextGroup);
    const int32_t match = load<int8_t>(record + kRound) * kMatchesPerRound + load<int8_t>(record + kMatch);
    const uint32_t pair = kMatchPairs + static_cast<uint32_t>(2 * match);
    const int32_t secondCell = group * kGroupSize + load<int8_t>(pair + 1);
    const int32_t firstCell = load<int8_t>(pair) + group * kGroupSize;
    call_game<void>(kInitSlotRecord, 0u);
    call_game<void>(kInitSlotRecord, 1u);

    store<uint8_t>(load<uint32_t>(context.address + kContextOptions) + kOptionsByte11, 0);
    const uint32_t cells = record + kCells;
    call_game<void>(kSetUpMatch, cells + static_cast<uint32_t>(kCellSize * firstCell),
                    cells + static_cast<uint32_t>(kCellSize * secondCell), record + kSidesSwapped,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kMatchMode))));
    call_game<void>(kClearListedFlags);

    const uint32_t firstBlock = record + kTeamBlocks + static_cast<uint32_t>(kOutfieldPlayers * firstCell);
    const uint32_t secondBlock = record + kTeamBlocks + static_cast<uint32_t>(kOutfieldPlayers * secondCell);
    const uint32_t firstEleven = context.address + kContextPlayers + 4;
    const uint32_t secondEleven = context.address + kContextPlayers + 4 * kElevenSize + 4;
    for (int32_t player = 0; player < kOutfieldPlayers; ++player) {
        const uint32_t slot = 4 * static_cast<uint32_t>(player);
        const bool swapped = load<int8_t>(record + kSidesSwapped) != 0;
        const uint32_t firstPlayer = load<uint32_t>((swapped ? secondEleven : firstEleven) + slot);
        const int8_t firstValue = load<int8_t>(firstBlock + static_cast<uint32_t>(player));
        const uint32_t secondPlayer = load<uint32_t>((swapped ? firstEleven : secondEleven) + slot);
        store<int8_t>(firstPlayer + kPlayerByte14, firstValue);
        store<int8_t>(secondPlayer + kPlayerByte14, load<int8_t>(secondBlock + static_cast<uint32_t>(player)));
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C085368, group_simulate_match, game::competition::simulate_match)
VS2_GAME_FUNCTION(0x0C089506, group_draw, game::competition::draw_groups)
VS2_GAME_FUNCTION(0x0C0895D2, group_simulate_marked, game::competition::simulate_marked_groups)
VS2_GAME_FUNCTION(0x0C08AE74, group_prepare_match, game::competition::prepare_group_match)