// The end of a match: the match assets are released, the competition records are brought up to date for the match
// mode (the phase word of the match state) and the screen that follows is chosen with match_select_slot.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReleaseAssets = 0x0C0845E0;           // match_release_assets()
constexpr uint32_t kStorePlayerBytes = 0x0C084602;        // competition_store_player_bytes()
constexpr uint32_t kResetRecordBlock = 0x0C093E5A;        // match_reset_record_block(block)
constexpr uint32_t kSwitchSides = 0x0C0BD6D4;             // match_switch_sides()
constexpr uint32_t kSelectSlot = 0x0C09A972;              // match_select_slot(screen)
constexpr uint32_t kSetPhase = 0x0C0A4A48;                // match_set_phase(phase)
constexpr uint32_t kAdvanceMatch = 0x0C086CFA;            // competition_advance_match(record)
constexpr uint32_t kSlotRecordScan = 0x0C087FEE;          // competition_slot_record_scan(record, cell, round)
constexpr uint32_t kSlotIsUnassigned = 0x0C087FC4;        // competition_slot_is_unassigned(record)
constexpr uint32_t kSoundCue8 = 0x0C115F4A, kSoundCueReset7 = 0x0C115F6A;
constexpr uint32_t kReleaseChannel = 0x0C124834;          // snd_channel_release(channel)

constexpr uint32_t kRecordBlock = 0x0C2E208C;             // word: the block match_reset_record_block resets
constexpr uint32_t kCompetitionRecord = 0x0C2DB094;       // word: the knockout / league record
constexpr uint32_t kSessionRecord = 0x0C2DA628;           // word: record with an s16 match count at +10
constexpr uint32_t kVersusRecord = 0x0C2DB3D8;            // word: record with a match count byte at +2
constexpr uint32_t kTrainingRecord = 0x0C2E48F4;          // word: record with a round byte at +0 and a count at +8
constexpr uint32_t kPendingWord = 0x0C2855CC;             // cleared when the match ends

constexpr uint32_t kStateSwitchRequest = 84;   // word of the match state: 1 = switch sides first
constexpr uint32_t kStateMode = 8;             // s16 of the match state: the match mode
constexpr uint32_t kStateEndTimer = 32;        // word of the match state
constexpr uint32_t kRecordSelected = 35;       // byte of the match record, 255 = none

// Screens match_select_slot starts.
constexpr uint32_t kScreenTitle = 4, kScreenVersus = 5, kScreenCompetition = 6, kScreenSession = 8;
constexpr uint32_t kScreenTrainingNext = 10, kScreenTrainingDone = 11;
constexpr uint32_t kScreenCompetitionOver = 12, kScreenCupWon = 13, kScreenLeagueWon = 15;

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }
int32_t match_mode(ContextPointer context) { return load<int16_t>(match_state(context) + kStateMode); }

void count_up_s16(uint32_t address) { store<int16_t>(address, static_cast<int16_t>(load<int16_t>(address) + 1)); }
void count_up_u8(uint32_t address) { store<uint8_t>(address, static_cast<uint8_t>(load<uint8_t>(address) + 1)); }

// The last stores of both routines: no record selected, the pending word cleared.
void clear_selection(ContextPointer context) {
    store<uint8_t>(load<uint32_t>(context.address + 0x0C) + kRecordSelected, 255);
    store<uint32_t>(kPendingWord, 0);
}

}  // namespace

// match_release_assets_and_switch @0C084876: releases the match assets, resets the record block, switches sides when
// the state asks for it, then by match mode: session (3) and versus (1) count their match and go to their screen;
// cup and league (2, 12) store the players' bytes, advance the competition and go on with it while a cell of the
// bracket is still open, otherwise to the winner's screen (13 cup, 15 league) or the competition-over one; mode 4
// goes to screen 11 and every other mode to the title. Then clears the selection.
void release_assets_and_switch(ContextPointer context) {
    GuestFrame frame(12);   // saved r12, r13 and pr
    call_game(kReleaseAssets);
    call_game(kResetRecordBlock, load<uint32_t>(kRecordBlock));
    if (load<uint32_t>(match_state(context) + kStateSwitchRequest) == 1) {
        store<uint32_t>(match_state(context) + kStateSwitchRequest, 0);
        call_game(kSwitchSides);
    }
    // r13 holds match_select_slot's address from here on; competition_slot_record_scan reads it as its first cell
    // count when the round byte is negative.
    LentRegister selectSlot(13, kSelectSlot);
    uint32_t screen;
    switch (match_mode(context)) {
        case 3:
            call_game(kStorePlayerBytes);
            count_up_s16(load<uint32_t>(kSessionRecord) + 10);
            screen = kScreenSession;
            break;
        case 1:
            call_game(kStorePlayerBytes);
            count_up_u8(load<uint32_t>(kVersusRecord) + 2);
            screen = kScreenVersus;
            break;
        case 2:
        case 12: {
            call_game(kStorePlayerBytes);
            LentRegister record(12, kCompetitionRecord);
            call_game(kAdvanceMatch, load<uint32_t>(kCompetitionRecord));
            const uint32_t competition = load<uint32_t>(kCompetitionRecord);
            const uint32_t cell = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(competition)));
            const uint32_t round = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(competition + 3)));
            if (call_game<int32_t>(kSlotRecordScan, competition, cell, round) != 0) {
                screen = kScreenCompetition;
                break;
            }
            if (call_game<int32_t>(kSlotIsUnassigned, load<uint32_t>(kCompetitionRecord)) != 0) {
                call_game(kSelectSlot, match_mode(context) == 12 ? kScreenCupWon : kScreenLeagueWon);
            } else {
                call_game(kSelectSlot, kScreenCompetitionOver);
            }
            clear_selection(context);
            return;
        }
        case 4: screen = kScreenTrainingDone; break;
        default: screen = kScreenTitle; break;
    }
    call_game(kSelectSlot, screen);
    clear_selection(context);
}

// match_release_store_and_select @0C0C3F54: counts the state's end timer down and, once it has run out (it was 0 or
// less), stores the players' bytes, stops the match sounds, clears the selection, releases sound channels 10 down to
// 5 and the match assets, then by match mode: 5..8 to the title, cup and league (2, 12) advance the competition, the
// session (3) and versus (1) modes count their match, training (4) counts its run and moves to the next round until
// round 4; any other mode goes on with match_set_phase(7) (a tail jump).
void release_store_and_select(ContextPointer context) {
    {
        GuestFrame frame(12);   // saved r12, r13 and pr
        const uint32_t timer = match_state(context) + kStateEndTimer;
        const uint32_t remaining = load<uint32_t>(timer) - 1;
        store<uint32_t>(timer, remaining);
        if (static_cast<int32_t>(remaining + 1) >= 1) return;

        call_game(kStorePlayerBytes);
        call_game(kSoundCue8);
        call_game(kSoundCueReset7);
        clear_selection(context);
        for (uint32_t channel = 10; channel >= 5; --channel) call_game(kReleaseChannel, channel);

        uint32_t screen;
        switch (match_mode(context)) {
            case 5:
            case 7:
            case 8:
            case 6:
                call_game(kReleaseAssets);
                screen = kScreenTitle;
                break;
            case 2:
            case 12:
                call_game(kReleaseAssets);
                call_game(kAdvanceMatch, load<uint32_t>(kCompetitionRecord));
                screen = kScreenCompetition;
                break;
            case 3:
                call_game(kReleaseAssets);
                count_up_s16(load<uint32_t>(kSessionRecord) + 10);
                screen = kScreenSession;
                break;
            case 1:
                call_game(kReleaseAssets);
                count_up_u8(load<uint32_t>(kVersusRecord) + 2);
                screen = kScreenVersus;
                break;
            case 4:
                call_game(kReleaseAssets);
                count_up_u8(load<uint32_t>(kTrainingRecord) + 8);
                if (load<int8_t>(load<uint32_t>(kTrainingRecord)) == 4) {
                    screen = kScreenTrainingDone;
                } else {
                    count_up_u8(load<uint32_t>(kTrainingRecord));
                    screen = kScreenTrainingNext;
                }
                break;
            default:
                call_game(kReleaseAssets);
                screen = 0;
                break;
        }
        if (screen != 0) {
            call_game(kSelectSlot, screen);
            return;
        }
    }
    tail_call_game(kSetPhase, 7u);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C084876, match_release_assets_and_switch, game::match::release_assets_and_switch)
VS2_GAME_FUNCTION(0x0C0C3F54, match_release_store_and_select, game::match::release_store_and_select)
