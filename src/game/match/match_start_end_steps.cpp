// Short match steps around the start and the end of a match: the menu-table pick, the slot set-up before the sides
// are chosen, the kick-off pad snapshot, the time-up / half-time entry, the level session statistics and an empty
// hook.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "match/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCtxOptions = 12;     // controller: the options record (match record)
constexpr uint32_t kCtxMatchState = 52;  // controller: the match state

uint32_t options_record(ContextPointer context) { return load<uint32_t>(context.address + kCtxOptions); }
uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + kCtxMatchState); }

void count_up_s16(uint32_t address) { store<int16_t>(address, static_cast<int16_t>(load<int16_t>(address) + 1)); }

}  // namespace

// match_init_menu_table (entry, value, flag): the table code a player set-up uses. Unless the match state's s16 +16
// is 19, an entry whose word in 0C2C023C (indexed by the entry's s8 +0) is 1 keeps `value`. Otherwise value 0 gives
// 11; 4 gives 13 without `flag`, else 14 or 15 by the entry's word in 0C2C0248; 10 gives 16 when `flag` and the word
// 0C2C0244 are set, else 12; any other value is kept.
uint32_t init_menu_table(uint32_t entry, uint32_t value, uint32_t flag, ContextPointer context) {
    constexpr uint32_t kFirstWords = 0x0C2C023C, kSecondWords = 0x0C2C0248, kSecondFlag = 0x0C2C0244;
    constexpr int16_t kKeepAllStage = 19;
    const auto entry_word = [&](uint32_t table) { return load<uint32_t>(table + 4 * signed_index(load<int8_t>(entry))); };
    if (load<int16_t>(match_state(context) + 16) != kKeepAllStage && entry_word(kFirstWords) == 1) return value;
    switch (value) {
    case 0:
        return 11;
    case 4:
        // The original also tests the table address 0C2C0248 for zero (never true).
        if (flag == 0) return 13;
        return entry_word(kSecondWords) == 1 ? 14 : 15;
    case 10:
        if (flag != 0 && load<uint32_t>(kSecondFlag) != 0) return 16;
        return 12;
    default:
        return value;
    }
}

// match_init_slot_and_clear_flags (block): initialises slot records 0 and 1, clears the options record's byte +11 and
// the listed players' flags, writes 112 to the block's bytes +6064 and +6066, then tail-jumps to match_set_up_sides
// (block + 6064, block + 6066, block + 12, the options record's s8 +10).
void init_slot_and_clear_flags(uint32_t block, ContextPointer context) {
    constexpr uint32_t kSetUpSides = 0x0C0855FA;       // match_set_up_sides(first, second, swap flag, mode)
    constexpr uint32_t kFirstCell = 6064, kSecondCell = 6066, kSwapFlag = 12;
    constexpr uint32_t kOptionsCleared = 11, kOptionsMode = 10;
    constexpr uint8_t kCellValue = 112;
    {
        GuestFrame frame(12);   // r13, pr and one local word
        call::match_init_slot_record(0);
        call::match_init_slot_record(1);
        store<uint8_t>(options_record(context) + kOptionsCleared, 0);
        call::player_clear_listed_flags();
        store<uint8_t>(block + kFirstCell, kCellValue);
        store<uint8_t>(block + kSecondCell, kCellValue);
        store<uint32_t>(frame[0], block + kFirstCell);   // the first argument goes through the local word
    }
    const int32_t mode = load<int8_t>(options_record(context) + kOptionsMode);
    tail_call_game(kSetUpSides, block + kFirstCell, block + kSecondCell, block + kSwapFlag, mode);
}

// match_kickoff_pad_check: copies the first word of pad ports 0 and 1 to 0C25B73C / 0C25B740, translates the GD
// error, counts up the s16 at 0C29E19E in match mode 2, resets the kick-off state and counts up the match state's
// s16 +14.
void kickoff_pad_check(ContextPointer context) {
    constexpr uint32_t kPadWords = 0x0C25B73C, kModeTwoCount = 0x0C29E19E;
    constexpr uint32_t kStateMode = 4, kStateCount = 14;
    GuestFrame frame(8);   // r8 and pr
    store<uint32_t>(kPadWords, load<uint32_t>(call::pad_port_get(0)));
    store<uint32_t>(kPadWords + 4, load<uint32_t>(call::pad_port_get(1)));
    call::gd_error_to_status();
    if (load<int16_t>(match_state(context) + kStateMode) == 2) count_up_s16(kModeTwoCount);
    call::match_reset_kickoff_state();
    count_up_s16(match_state(context) + kStateCount);
}

// match_init_stats_and_time_up: initialises the team statistics of the options record's team (+11), sets the state
// bytes, plays the whistle (cue 8, effect 309), clears 0C2E46BC and 0C29DD20, sets the match state's +32 to 490,
// shows "time up" when 0C25B77C is set and the state's +84 is 1 (else "half time"), puts the player record at
// controller +28 into state 21, clears 0C2E4720..0C2E4728 and counts up the state's s16 +20.
void init_stats_and_time_up(ContextPointer context) {
    constexpr uint32_t kOptionsTeam = 11, kCtxPlayer = 28;
    constexpr uint32_t kStateTimer = 32, kStateHalf = 84, kStateStep = 20;
    constexpr uint32_t kClearedHalf = 0x0C2E46BC, kClearedWord = 0x0C29DD20, kTimeUpFlag = 0x0C25B77C;
    constexpr uint32_t kClearedWords = 0x0C2E4720;
    constexpr int32_t kEffect = 309, kTimer = 490;
    GuestFrame frame(8);   // r13 and pr
    call::team_init_match_stats(static_cast<uint32_t>(load<uint8_t>(options_record(context) + kOptionsTeam)));
    call::match_set_state_bytes(1, 1, 1, 1);
    call::snd_cue_cmd_8();
    call::snd_play_se_command_2(kEffect);
    store<uint16_t>(kClearedHalf, 0);
    store<int32_t>(match_state(context) + kStateTimer, kTimer);
    store<uint32_t>(kClearedWord, 0);
    if (load<uint32_t>(kTimeUpFlag) != 0 && load<uint32_t>(match_state(context) + kStateHalf) == 1)
        call::hud_show_time_up();
    else
        call::hud_show_half_time();
    call::player_enter_state_21(load<uint32_t>(context.address + kCtxPlayer));
    store<uint32_t>(kClearedWords, 0);
    store<uint32_t>(kClearedWords + 4, 0);
    store<uint32_t>(kClearedWords + 8, 0);
    count_up_s16(match_state(context) + kStateStep);
}

// match_level_session_step: adds the options record's words +0 and +4 to the play totals and clears them, then for
// both sides records the duration word (+36 of the side's 36-byte block) and the finished session. Returns the
// options record's s8 +8.
int32_t level_session_step(ContextPointer context) {
    constexpr uint32_t kSideBlocks = 36, kSideBlockBytes = 36, kOptionsMode = 8;
    constexpr int32_t kSides = 2;
    GuestFrame frame(28);   // r9..r13, pr and one local word
    const uint32_t options = options_record(context);
    store<uint32_t>(frame[0], options);
    call::stat_add_totals(load<uint32_t>(load<uint32_t>(frame[0])), load<uint32_t>(options + 4));
    const uint32_t cleared = options_record(context);
    store<uint32_t>(cleared + 4, 0);
    store<uint32_t>(cleared, 0);
    for (int32_t side = 0;;) {
        const uint32_t block = options_record(context) + kSideBlocks + kSideBlockBytes * static_cast<uint32_t>(side);
        call::stat_record_duration(load<uint32_t>(block));
        call::stat_record_session(side);
        ++side;
        if (side >= kSides) break;
        loop_back_edge(0x0C0AC1C8);
    }
    return load<int8_t>(options_record(context) + kOptionsMode);
}

// match_noop_hook_2: returns at once.
void noop_hook_2() {}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0FEFCA, match_init_menu_table, game::match::init_menu_table)
VS2_GAME_FUNCTION(0x0C084A88, match_init_slot_and_clear_flags, game::match::init_slot_and_clear_flags)
VS2_GAME_FUNCTION(0x0C098186, match_kickoff_pad_check, game::match::kickoff_pad_check)
VS2_GAME_FUNCTION(0x0C0C36D8, match_init_stats_and_time_up, game::match::init_stats_and_time_up)
VS2_GAME_FUNCTION(0x0C0AC19C, match_level_session_step, game::match::level_session_step)
VS2_GAME_FUNCTION(0x0C116BE0, match_noop_hook_2, game::match::noop_hook_2)
