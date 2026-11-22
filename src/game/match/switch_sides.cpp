// Switching the two teams' sides: the side records of the match, the players' side-dependent bytes, the parts of
// every player model and the formations are exchanged and rebuilt.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kTeamSwapSides = 0x0C1026E4;          // team_swap_sides()
constexpr uint32_t kSwapSideRecords = 0x0C0BD5F8;        // match_swap_side_records()
constexpr uint32_t kPlayerSetupParts = 0x0C0DFB14;       // player_setup_parts(record)
constexpr uint32_t kTeamResetPlayerTables = 0x0C0E137A;  // team_reset_player_tables()
constexpr uint32_t kTeamSetupFormation = 0x0C0FDD30;     // team_setup_formation(team)
constexpr uint32_t kFollowUp = 0x0C0E03A0;               // called with a player record (reads the clock)

constexpr uint32_t kLabelTable = 0x0C2E48E0;        // word: pointer to a byte table indexed from +30
constexpr uint32_t kFlagPairA = 0x0C2C023C;         // two words, exchanged
constexpr uint32_t kFollowUpPending = 0x0C2C0244;   // word: 1 when the follow-up is wanted
constexpr uint32_t kFlagPairB = 0x0C2C0248;         // two words, exchanged
constexpr uint32_t kSideToggle = 0x0C25B780;        // word, flipped on every switch

// Fields of the match context (r14).
constexpr uint32_t kContextSides = 12;              // word: the match's side block
constexpr uint32_t kContextPhase = 52;              // word: phase record with an s16 at +8 (0 = nothing to switch)
constexpr uint32_t kContextTeams = 76;              // words: team records
constexpr uint32_t kContextSwapPair = 92;           // two words: addresses of words exchanged through them
constexpr uint32_t kContextPlayers = 196;           // words: the 22 player records
constexpr uint32_t kContextPartsRecords = 44516;    // 22 records of 4096 bytes handed to player_setup_parts
constexpr uint32_t kPartsRecordSize = 4096;
constexpr uint32_t kPartsRecordsEnd = 0x16000;
constexpr uint32_t kPlayerCount = 22;

// Fields of the side block.
constexpr uint32_t kSidesFlag = 8;                  // s8
constexpr uint32_t kSidesCurrent = 10;              // s8, flipped: the index of the current side record
constexpr uint32_t kSidesToggle = 12;               // s8, flipped unless it is -2
constexpr uint32_t kSidesWordsA = 16;               // two words, exchanged
constexpr uint32_t kSidesWordsB = 24;               // two words, exchanged
constexpr uint32_t kSidesLabel = 35;                // u8, 255 = none
constexpr uint32_t kFirstSide = 36;                 // two 36-byte side records, at +36 and +72
constexpr uint32_t kSecondSide = 72;
constexpr uint32_t kSideRecordSize = 36;
constexpr uint32_t kSideRecordTag = 8;              // s8 inside a side record
constexpr int32_t kTagFull = 37;
constexpr uint32_t kLabelBase = 30;                 // offset into the label table
constexpr uint8_t kLabelMarker = 38;
constexpr uint32_t kNoLabel = 255;
constexpr int32_t kNoToggle = -2;

// Fields of the player records.
constexpr uint32_t kPlayerSideByte = 16;            // s8, exchanged between the two squads
constexpr uint32_t kPlayerRecord = 3328;            // word: record with side bytes at +14 and +15
constexpr uint32_t kRecordByte14 = 14, kRecordByte15 = 15;
constexpr uint32_t kTeamLeaderIndex = 44;           // word of a team record: index of a player

// Exchanges the words at two addresses.
void exchange_words(uint32_t a, uint32_t b) {
    const uint32_t second = load<uint32_t>(b);
    const uint32_t first = load<uint32_t>(a);
    store<uint32_t>(a, second);
    store<uint32_t>(b, first);
}

void exchange_bytes(uint32_t a, uint32_t b) {
    const uint8_t first = load<uint8_t>(a);
    const uint8_t second = load<uint8_t>(b);
    store<uint8_t>(b, first);
    store<uint8_t>(a, second);
}

}  // namespace

// match_switch_sides @0C0BD6D4: when the match phase says so, switches the sides of the two teams: the two side records
// of the side block trade places through a stack copy while team_swap_sides runs in between, two word pairs and two
// toggle bytes of the block are changed, the label table is updated for both sides, the first and second half of the
// 22 players swap their side bytes, the parts of all 22 player models are rebuilt and the word pairs, the swap pair
// and the formations are redone. The follow-up routine runs for the leader of the other team when a flag word asks
// for it and the other side record is full.
void match_switch_sides(ContextPointer context) {
    GuestFrame frame(72);  // 5 registers, pr and 48 bytes of locals: three pointers and a 36-byte side record copy
    constexpr uint32_t kSavedRecord = 12;
    const auto sides = [&]() { return load<uint32_t>(context.address + kContextSides); };

    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + 8) == 0) return;

    copy_struct_words(frame[kSavedRecord], sides() + kFirstSide, kSideRecordSize);
    call_game<void>(kTeamSwapSides);
    store<uint32_t>(frame[8], sides());
    copy_struct_words(sides() + kFirstSide, sides() + kSecondSide, kSideRecordSize);
    copy_struct_words(sides() + kSecondSide, frame[kSavedRecord], kSideRecordSize);

    store<uint32_t>(frame[4], sides());
    exchange_words(sides() + kSidesWordsA, sides() + kSidesWordsA + 4);
    store<uint32_t>(frame[0], sides());
    exchange_words(sides() + kSidesWordsB, sides() + kSidesWordsB + 4);
    if (load<int8_t>(sides() + kSidesToggle) != kNoToggle) {
        store<uint8_t>(sides() + kSidesToggle, static_cast<uint8_t>(load<int8_t>(sides() + kSidesToggle) ^ 1));
    }
    store<uint8_t>(sides() + kSidesCurrent, static_cast<uint8_t>(load<int8_t>(sides() + kSidesCurrent) ^ 1));

    // The label byte flips between the two sides; the label table marks the new one and keeps the other side's tag.
    if (load<uint8_t>(sides() + kSidesLabel) != kNoLabel) {
        store<uint8_t>(sides() + kSidesLabel, static_cast<uint8_t>(load<int8_t>(sides() + kSidesLabel) ^ 1));
        const uint32_t now = load<uint8_t>(sides() + kSidesLabel);
        store<uint8_t>(load<uint32_t>(kLabelTable) + kLabelBase + now, kLabelMarker);
        const uint32_t before = load<uint8_t>(sides() + kSidesLabel) ^ 1u;
        const uint32_t target = load<uint32_t>(kLabelTable) + kLabelBase + before;
        const uint32_t record = sides() + kFirstSide + kSideRecordSize * before;
        store<uint8_t>(target, static_cast<uint8_t>(load<int8_t>(record + kSideRecordTag)));
    }

    // Player i of the first squad swaps with player 11 + i: the side byte and the bytes at +14 / +15 of the records.
    const uint32_t players = context.address + kContextPlayers;
    for (uint32_t offset = 0; offset < 4 * (kPlayerCount / 2); offset += 4) {
        const uint32_t other = load<uint32_t>(players + offset + 4 * (kPlayerCount / 2));
        const uint32_t player = load<uint32_t>(players + offset);
        const uint32_t other_record = load<uint32_t>(other + kPlayerRecord);
        const uint32_t record = load<uint32_t>(player + kPlayerRecord);
        exchange_bytes(other + kPlayerSideByte, player + kPlayerSideByte);
        exchange_bytes(record + kRecordByte14, other_record + kRecordByte14);
        exchange_bytes(record + kRecordByte15, other_record + kRecordByte15);
    }

    exchange_words(kFlagPairA, kFlagPairA + 4);
    for (uint32_t offset = 0; offset < kPartsRecordsEnd; offset += kPartsRecordSize) {
        call_game<void>(kPlayerSetupParts, context.address + kContextPartsRecords + offset);
    }
    call_game<void>(kTeamResetPlayerTables);

    if (load<uint32_t>(kFollowUpPending) == 1) {
        const uint32_t block = sides();
        if (load<int8_t>(block + kSidesFlag) == 0) {
            const int32_t other_side = 1 - load<int8_t>(block + kSidesCurrent);
            const uint32_t other_record = block + kFirstSide + kSideRecordSize * static_cast<uint32_t>(other_side);
            if (load<int8_t>(other_record + kSideRecordTag) == kTagFull) {
                const int32_t again = 1 - load<int8_t>(sides() + kSidesCurrent);
                const uint32_t team =
                    load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(again));
                const uint32_t player = load<uint32_t>(context.address + kContextPlayers +
                                                       4 * load<uint32_t>(team + kTeamLeaderIndex));
                call_game<void>(kFollowUp, player);
            }
        }
    }

    // Exchange the words the two entries of the swap pair point at.
    {
        const uint32_t pair = context.address + kContextSwapPair;
        const uint32_t second = load<uint32_t>(pair + 4);
        const uint32_t first = load<uint32_t>(pair);
        const uint32_t second_value = load<uint32_t>(second);
        const uint32_t first_value = load<uint32_t>(first);
        store<uint32_t>(first, second_value);
        store<uint32_t>(load<uint32_t>(context.address + kContextSwapPair + 4), first_value);
    }
    call_game<void>(kSwapSideRecords);
    exchange_words(kFlagPairB, kFlagPairB + 4);
    call_game<void>(kTeamSetupFormation, load<uint32_t>(context.address + kContextTeams));
    call_game<void>(kTeamSetupFormation, load<uint32_t>(context.address + kContextTeams + 4));
    store<uint32_t>(kSideToggle, load<uint32_t>(kSideToggle) ^ 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BD6D4, match_switch_sides, game::match::match_switch_sides)
