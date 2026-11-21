// Small state helpers of the player records: slot selection, the team slot check, record clears, mode codes and the
// packed state bytes.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamMarkerA = 0x318;  // word in a team record: slot marker, reset to "none" when a slot is picked
constexpr uint32_t kTeamMarkerB = 0x31C;  // word in a team record: second slot marker
constexpr uint32_t kNone = 0xFFFFFFFE;    // "no slot / no player"

// Stores `slot` at +`slotOffset` of the record and the team record it names at `teamOffset`, then clears the team's
// two slot markers.
void select_slot(uint32_t record, uint32_t slot, uint32_t slotOffset, uint32_t teamOffset, ContextPointer context) {
    const MatchContext ctx(context);
    store<uint8_t>(record + slotOffset, static_cast<uint8_t>(slot));
    const uint32_t team = ctx.team(static_cast<uint8_t>(slot));
    store<uint32_t>(record + teamOffset, team);
    store<uint32_t>(team + kTeamMarkerA, kNone);
    store<uint32_t>(load<uint32_t>(record + teamOffset) + kTeamMarkerB, kNone);
}

}  // namespace

// Records team `slot` as the record's first selection (+8 slot, +0 team record) and clears the team's markers.
void player_select_slot_a(uint32_t record, uint32_t slot, ContextPointer context) {
    constexpr uint32_t kSlot = 0x08;
    constexpr uint32_t kTeam = 0x00;
    select_slot(record, slot, kSlot, kTeam, context);
}

// Same for the second selection (+9 slot, +4 team record).
void player_select_slot_b(uint32_t record, uint32_t slot, ContextPointer context) {
    constexpr uint32_t kSlot = 0x09;
    constexpr uint32_t kTeam = 0x04;
    select_slot(record, slot, kSlot, kTeam, context);
}

// True when the player the record's slot byte +0x154 names has team byte `team` (+0x0E); false when no slot is set.
int32_t player_check_slot_team(uint32_t record, uint32_t team, ContextPointer context) {
    constexpr uint32_t kSlotByte = 0x154;  // s8, -2 when unset
    constexpr uint32_t kPlayerTeam = 0x0E;
    const MatchContext ctx(context);
    if (load<int8_t>(record + kSlotByte) == -2) return 0;
    const uint32_t player = ctx.player(load<int8_t>(record + kSlotByte));
    return static_cast<uint32_t>(team & 0xFF) == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeam)))
               ? 1
               : 0;
}

// Zeroes a 42-byte AI record: words at +0, +8, +12, halves at +4 and +6, and the six floats +16..+36.
void player_clear_record(uint32_t record) {
    store<uint32_t>(record, 0);
    store<uint32_t>(record + 12, 0);
    store<uint32_t>(record + 8, 0);
    store<uint16_t>(record + 6, 0);
    store<uint16_t>(record + 4, 0);
    for (uint32_t offset = 36; offset >= 16; offset -= 4) store<float>(record + offset, 0.0f);
}

// Resets a record: clears the team's pending flags when they equal 3, then zeroes the selection and counters and
// raises the "stable" flag when the match has a valid tick and a large enough x offset.
void player_clear_state_flags(uint32_t record, ContextPointer context) {
    constexpr uint32_t kSelected = 0x10;        // word: player index, -2 when none
    constexpr uint32_t kTeamFlagA = 0x18;       // byte in the team record
    constexpr uint32_t kTeamFlagB = 0x339;      // byte in the team record
    constexpr uint32_t kFlagPending = 3;
    constexpr uint32_t kWorldFlag = 0x3958;     // byte in the world record
    constexpr uint32_t kRaisedFlag = 0x0C29E16E;  // byte set to 1 when the check below passes
    const float kSmallOffset = float_from_bits(0x40891EB8);
    const MatchContext ctx(context);
    if (load<uint32_t>(record + kSelected) != kNone) {
        const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(record + kSelected)));
        const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
        if (load<uint8_t>(team + kTeamFlagA) == kFlagPending) store<uint8_t>(team + kTeamFlagA, 0);
        if (load<uint8_t>(team + kTeamFlagB) == kFlagPending) store<uint8_t>(team + kTeamFlagB, 0);
    }
    store<uint32_t>(record + 4, 1);
    store<uint32_t>(record + 112, 0);
    store<uint32_t>(record + 96, 0);
    store<uint32_t>(record + 92, 0);
    store<uint32_t>(record, 0);
    store<uint32_t>(record + kSelected, kNone);
    store<float>(record + 72, 0.0f);
    store<float>(record + 68, 0.0f);
    store<uint32_t>(record + 80, 0);
    store<uint32_t>(record + 76, 0);
    store<uint32_t>(record + 84, 0);
    store<uint8_t>(record + 88, 0);
    store<uint32_t>(record + 100, 40);
    store<uint8_t>(record + 89, 0);
    const uint32_t clock = context_word(context, kCtxClock);
    if (load<int16_t>(clock + 8) != 0) {
        if (load<int8_t>(ctx.world() + kWorldFlag) != 0) {
            const float offset = load<float>(record + 36);
            if (kSmallOffset > std::fabs(offset)) store<uint8_t>(kRaisedFlag, 1);
        }
    }
}

// Sets the mode byte (+10) from a code: 3 for code 12, else the match mode byte when the option record's byte +35 is
// 255 (otherwise 2); then loads the 16-bit entry for the code from a table and sets the six colour words of the
// palette block (two variants, chosen by flags when the match mode is 1).
void player_set_mode_from_code(uint32_t record, uint32_t code, ContextPointer context) {
    constexpr uint32_t kMode = 10;                // byte
    constexpr uint32_t kEntry = 8;                // u16
    constexpr uint32_t kOptionSelector = 35;      // byte in the options record
    constexpr uint32_t kOptionFlagsA = 100, kOptionFlagsB = 64;  // words in the options record
    constexpr uint32_t kModeByte = 2;             // byte in the mode record
    constexpr uint32_t kModeTable = 0x0C16E85A;   // 26 bytes per mode, 2 per code
    constexpr uint32_t kModeRowSize = 26;
    constexpr uint32_t kPaletteBlock = 0x0C199F78;
    constexpr uint32_t kPaletteA = 0x80B8C8B8, kPaletteB = 0x80D0E8D0;
    constexpr uint32_t kPaletteOffsets[] = {272, 216, 160, 104, 72, 4};
    const uint32_t options = context_word(context, kCtxOptions);
    const uint32_t modeRecord = context_word(context, kCtxModeRecord);
    if ((code & 0xFF) == 12) {
        store<uint8_t>(record + kMode, 3);
    } else if (load<uint8_t>(options + kOptionSelector) == 255) {
        store<uint8_t>(record + kMode, static_cast<uint8_t>(load<int8_t>(modeRecord + kModeByte)));
    } else {
        store<uint8_t>(record + kMode, 2);
    }
    const uint32_t row = kModeRowSize * load<uint8_t>(record + kMode);
    store<uint16_t>(record + kEntry, static_cast<uint16_t>(load<int16_t>(kModeTable + row + 2 * (code & 0xFF))));
    uint32_t palette;
    if (load<uint8_t>(modeRecord + kModeByte) == 1 &&
        ((load<uint32_t>(options + kOptionFlagsB) | load<uint32_t>(options + kOptionFlagsA)) & 0x20) != 0x20) {
        palette = kPaletteA;
    } else {
        palette = kPaletteB;
    }
    for (const uint32_t offset : kPaletteOffsets) store<uint32_t>(kPaletteBlock + offset, palette);
}

// Looks up, for each of the two player records of the options record (+36 and +72), a state byte from a table indexed
// by their pair of bytes (+8 and +7); stores them to the first two outputs (-2 when the +8 byte is -2) and the one
// belonging to the current match half (the u16 at 0x0C2E45E4 below 16384: the first) to the third.
void player_pack_state_bytes(uint32_t outA, uint32_t outB, uint32_t outC, ContextPointer context) {
    constexpr uint32_t kFirst = 36;  // the two 36-byte player records inside the options record start here
    constexpr uint32_t kRowByte = 8, kColumnByte = 7;
    constexpr uint32_t kStateTable = 0x0C16EC88;      // 2 bytes per row
    constexpr uint32_t kHalfCounter = 0x0C2E45E4;     // u16
    constexpr int32_t kSecondHalf = 16384;
    constexpr int32_t kNoRow = -2;
    const uint32_t options = context_word(context, kCtxOptions);
    const uint32_t first = options + kFirst, second = first + 36;
    const int32_t columnA = load<int8_t>(first + kColumnByte);
    const int32_t columnB = load<int8_t>(second + kColumnByte);
    const int32_t rowA = load<int8_t>(first + kRowByte);
    const int32_t rowB = load<int8_t>(second + kRowByte);
    store<uint8_t>(outA, rowA == kNoRow ? static_cast<uint8_t>(kNoRow)
                                        : static_cast<uint8_t>(load<int8_t>(kStateTable + 2 * rowA + columnA)));
    store<uint8_t>(outB, rowB == kNoRow ? static_cast<uint8_t>(kNoRow)
                                        : static_cast<uint8_t>(load<int8_t>(kStateTable + 2 * rowB + columnB)));
    const bool secondHalf = static_cast<int32_t>(load<uint16_t>(kHalfCounter)) >= kSecondHalf;
    store<uint8_t>(outC, static_cast<uint8_t>(load<int8_t>(secondHalf ? outB : outA)));
}

// Stores the three packed state bytes into the record (+2, +3, +4), then two option bytes (+44, +80) into +5, +6.
void player_read_state_bytes(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 20;  // r13, pr and 12 bytes of locals
    constexpr uint32_t kOptionByteA = 44, kOptionByteB = 80;
    const GuestFrame frame(kFrameBytes);
    call_game<void>(0x0C0F947E, frame[0], frame[4], frame[8], context);
    store<uint8_t>(record + 2, static_cast<uint8_t>(load<int8_t>(frame[0])));
    store<uint8_t>(record + 3, static_cast<uint8_t>(load<int8_t>(frame[4])));
    store<uint8_t>(record + 4, static_cast<uint8_t>(load<int8_t>(frame[8])));
    const uint32_t options = context_word(context, kCtxOptions);
    store<uint8_t>(record + 5, static_cast<uint8_t>(load<int8_t>(options + kOptionByteA)));
    store<uint8_t>(record + 6, static_cast<uint8_t>(load<int8_t>(context_word(context, kCtxOptions) + kOptionByteB)));
}

// Returns `matched` when `angle` equals one of the two 16-bit angles at +0x64 / +0x66 of the record; otherwise
// 1 when the angle differs from the reference word at +0x50 by at least a quarter turn, else 0.
int32_t player_angle_within_limit(uint32_t record, uint32_t angle, int32_t matched) {
    constexpr uint32_t kAngleA = 0x64, kAngleB = 0x66;  // u16
    constexpr uint32_t kReference = 0x50;               // word, low 16 bits used
    constexpr int32_t kQuarterTurn = 16383;
    const uint32_t value = angle & 0xFFFF;
    if (value == load<uint16_t>(record + kAngleB) || value == load<uint16_t>(record + kAngleA)) return matched;
    const int32_t difference = static_cast<int16_t>(load<uint32_t>(record + kReference) - angle);
    const uint32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    return static_cast<int32_t>(magnitude) >= kQuarterTurn ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EF26A, player_select_slot_a, game::player::player_select_slot_a)
VS2_GAME_FUNCTION(0x0C0EF2A0, player_select_slot_b, game::player::player_select_slot_b)
VS2_GAME_FUNCTION(0x0C0F5162, player_check_slot_team, game::player::player_check_slot_team)
VS2_GAME_FUNCTION(0x0C0F91D4, player_clear_record, game::player::player_clear_record)
VS2_GAME_FUNCTION(0x0C0F5824, player_clear_state_flags, game::player::player_clear_state_flags)
VS2_GAME_FUNCTION(0x0C0F9590, player_set_mode_from_code, game::player::player_set_mode_from_code)
VS2_GAME_FUNCTION(0x0C0F947E, player_pack_state_bytes, game::player::player_pack_state_bytes)
VS2_GAME_FUNCTION(0x0C0F94FA, player_read_state_bytes, game::player::player_read_state_bytes)
VS2_GAME_FUNCTION(0x0C102502, player_angle_within_limit, game::player::player_angle_within_limit)
