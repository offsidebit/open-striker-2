// The name-entry screen (the table at 0C2E48E0 holds each side's current character at +30 + side): the screen set-up,
// the per-frame update of both sides, the other side's random pick, one side's entry update, the name tags and the
// cursor of the character grid. One side's pad moves the cursor over the 4 x 8 grid of character codes at 0C17AEF0,
// with two extra cells left of column 0 for the codes 37 and 38 ('%' and '&' in text_char_grid_cell's terms), which the
// table's +0, +8 and +16 words enable.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kGridCell = 0x0C108566;          // text_char_grid_cell(character, &row, &column)
constexpr uint32_t kPlaySoundEffect = 0x0C11603E;   // snd_play_se_a(effect)
constexpr uint32_t kCharacterGrid = 0x0C17AEF0;     // u32 character code per cell, 8 cells per row
constexpr uint32_t kGridColumns = 8;

// Pad masks: one 44-byte entry per value of a side's list word (match controller +0x5C + 4 * side), ANDed with the
// pad word at controller +0x44. Words +28/+32 step the grid column (index % 8) up/down, +36/+40 the row (index / 8);
// which pad directions they hold is not established.
constexpr uint32_t kPadMasks = 0x0C192EC8;
constexpr uint32_t kPadMaskEntry = 44;
constexpr uint32_t kMaskColumnUp = 28, kMaskColumnDown = 32, kMaskRowUp = 36, kMaskRowDown = 40;
constexpr uint32_t kSideLists = 0x5C;
constexpr uint32_t kPadWord = 0x44;

// Name table fields.
constexpr uint32_t kTableCharacters = 30;           // s8 per side: the current character
constexpr uint32_t kTableEnableA = 0;               // u32: 1 enables code 37 in the gap column
constexpr uint32_t kTableEnableB = 8;               // u32
constexpr uint32_t kTableEnableC = 16;              // u32

constexpr uint32_t kDrawEntryCharacter = 0x0C10802C;  // hud_draw_entry_character(table, mode, character, side)
constexpr uint32_t kGridCursorStep = 0x0C1083B8;     // hud_name_grid_cursor_step(table, side, sound)
constexpr uint32_t kCodeSequence0 = 0x0C1081B4;      // hud_code_entry_sequence0(table, side)
constexpr uint32_t kCodeSequence1 = 0x0C10825E;      // hud_code_entry_sequence1(table, side)
constexpr uint32_t kCodeSequence3 = 0x0C108330;      // hud_code_entry_sequence3(table, side)
constexpr uint32_t kUpdateEntry = 0x0C107B46;        // hud_name_entry_update(table, side)
constexpr uint32_t kDrawNameTag = 0x0C1074F2;        // hud_draw_name_tag(code, side)
constexpr uint32_t kPlaceEntryLabel = 0x0C1073C8;    // hud_place_entry_label(side)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;   // sprite_layer_alloc(layer, x, y, frame)

// The side's slot record (match record +0x24 + 0x24 * side).
constexpr uint32_t kSlotState = 8;                   // s8, -2 while the side enters its name
constexpr uint32_t kSlotActive = 24;                 // s8, non-zero for a side taking part
constexpr int8_t kStateEntering = -2;

// A button sequence per side: the counter's low two bits pick the next button (word index into the
// side's pad mask entry: words +32, +40, +28, +36) that advances it.
constexpr uint32_t kSequenceCounters = 0x0C2E6504;   // u8 per side
constexpr uint32_t kSequenceDirections = 0x0C17B1F6; // u8 word index per step
constexpr uint32_t kConfirmBit = 4;                  // pad word bit of side 0's confirm (side 1: 16 bits higher)
constexpr uint32_t kStateWord8 = 8;                  // match state: s16, 0 runs the two-player checks
constexpr uint32_t kStateWord28 = 28;                // match state: u32 cleared once both sides confirmed
constexpr uint32_t kMatchByte34 = 34;                // match record: u8 shown for the character 38
constexpr uint32_t kTitleLayout = 0x0C1A9B8A;        // sprite layout entry of the title (+4 width - 1)
constexpr uint32_t kSetSlotValue = 0x0C0AC1FC;       // match_set_slot_value(slot, value)
constexpr uint32_t kSlotPairUpdate = 0x0C0AC22C;     // match_update_slot_roles(slot)
constexpr uint32_t kMarkerBySlot = 0x0C1076EE;       // hud_draw_marker_by_slot(character, slot)
constexpr uint32_t kEntryFinish = 0x0C107A9A;        // 0C107A9A(table, side)
constexpr uint32_t kSpriteSetFields = 0x0C122D4E;    // sprite_layer_free_in_rect(layer, a, b, c, [stack] d)
constexpr uint32_t kRandomFloat = 0x0C10AA1C;        // rand_float_abs() -> [0, 1)
constexpr uint32_t kHideSideMarkers = 0x0C10742A;    // hud_hide_side_markers(side)
constexpr uint32_t kSlotIsHold = 0x0C0AD632;         // match_slot_is_hold(slot)
constexpr uint32_t kCodeFlags = 0x0C1079C0;          // hud_name_entry_code_flags(table, on, bits, side, [stack] other)
constexpr uint32_t kQueuePatternF6E6 = 0x0C0767A0;   // snd_queue_push_pattern_f6_e6(queue, count)
constexpr uint32_t kQueuePattern7351 = 0x0C0766C0;   // snd_queue_push_pattern_7351(queue, count)
constexpr uint32_t kQueuePattern226 = 0x0C07674A;    // snd_queue_push_pattern_22_6(queue, count)
constexpr uint32_t kSideFlags = 0x0C2C023C;          // s32 per side (match_state_checks.cpp)
constexpr uint32_t kWord2855CC = 0x0C2855CC;         // u32 set when a slot's flag word has bit 6
constexpr uint32_t kPadWord3C = 0x3C;                // match controller: a second pad word
constexpr uint32_t kMaskWord4 = 4;                   // pad mask entry: word ANDed with the second pad word
constexpr uint32_t kSlotHold = 32;                   // slot record: u32, 1 while held
constexpr uint32_t kSlotFlags = 28;                  // slot record: u32 flag word
constexpr uint32_t kHideSideMarkersB = 0x0C107486;   // hud_hide_side_markers_b(side)
constexpr uint32_t kNameEntryTable = 0x0C2E48E0;     // u32 the name table of the screen
constexpr uint32_t kStatePairs = 0x0C17ADBE;         // three s8 per state code: +0 first, +1 second index
constexpr uint32_t kPortraitOf = 0x0C134758;         // s8 portrait row per index
constexpr uint32_t kPortraits = 0x0C17B028;          // 10-byte rows of s16 sprite frames
constexpr uint32_t kPortraitWidthLayout = 0x0C1A9BC0;  // sprite layout entry (+4 width - 1)
constexpr uint32_t kSlotWord20 = 20;                 // slot record: u32, 1 forces the default portraits
constexpr uint32_t kSetNameChar = 0x0C107966;        // hud_set_name_char(table, side)
constexpr uint32_t kSlotFlagCheck = 0x0C0AD3D6;      // match_slot_flag_check() -> u8
constexpr uint32_t kSlotFlagBit6 = 0x0C0AD5F6;       // match_current_slot_flag_bit6() -> 0 / 1
constexpr uint32_t kSlotFlagBit8 = 0x0C0AD5D8;       // match_current_slot_flag_bit8() -> 0 / 1
constexpr uint32_t kGridFrames = 0x0C17AF88;         // s16 sprite frame per grid index (32)
constexpr uint32_t kBannerWords = 0x0C2E6750;        // two u32 words; either set shows banner A
constexpr uint32_t kBannerALayout = 0x0C1A302C;      // sprite layout entries (+4 width - 1)
constexpr uint32_t kBannerBLayout = 0x0C1A9B84;
constexpr uint32_t kGridCells = 32;
constexpr int32_t kCodeA = 37, kCodeB = 38;
constexpr int32_t kLastRow = 3, kLastColumn = 7, kGapColumn = -1;
constexpr uint32_t kMoveSound = 287;

}  // namespace

// hud_draw_name_tag @0C1074F2: the name tag of `side` (a byte) for `code`. The code selects a pair of indices (state
// table 0C17ADBE) whose portrait rows give the sprite frames; the side's character 37, the character 38 with
// 0C2855CC raised, or slot word +20 set use index 13 for both. The first frame is drawn on layer 0 and, when
// allocated, its scale words +16/+20 are stretched by 9/7; two more frames follow at x 8 (or 4 for the odd rows
// 1, 3, 5, 8, 10, 12; 59 / 55 for side 1), and while the side is entering three more, the last frame 21200. The x
// positions and frames are kept in the original's stack bytes and halfwords. Returns the last sprite (or the slot
// state byte when the side is not entering), as the original leaves in r0.
uint32_t draw_name_tag(uint32_t code, uint32_t sideArgument, ContextPointer context) {
    constexpr float kStretch = 9.0f, kStretchDivisor = 7.0f;
    constexpr uint32_t kSpriteScaleX = 16, kSpriteScaleY = 20;
    constexpr uint32_t kDefaultIndex = 13;
    constexpr uint32_t kTagFrame = 21200;
    GuestFrame frame(56);    // three saved registers, pr and 40 bytes of locals
    const uint32_t side = sideArgument & 0xFF;
    const bool second = side != 0;
    const uint32_t frameA = frame[4], frameB = frame[8], frameC = frame[12], frameD = frame[16], frameE = frame[20];
    const uint32_t xTitle = frame[24], xFirst = frame[28], xFourth = frame[32], xFifth = frame[36];
    store<uint8_t>(xFirst, second ? 60 : 9);
    uint32_t xRow = second ? 59 : 8;
    store<uint8_t>(xFourth, second ? 46 : 25);
    store<uint8_t>(xFifth, second ? 47 : 26);
    store<uint8_t>(xTitle, second ? 56 : 21);

    const int32_t character = load<int8_t>(load<uint32_t>(kNameEntryTable) + kTableCharacters + side);
    const uint32_t slot = load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side;
    uint32_t first, other;
    if (character == kCodeA || (character == kCodeB && load<uint32_t>(kWord2855CC) == 1) ||
        load<uint32_t>(slot + kSlotWord20) == 1) {
        first = other = kDefaultIndex;
    } else {
        const uint32_t pair = kStatePairs + 3 * static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(code)));
        first = static_cast<uint32_t>(load<int8_t>(pair));
        other = static_cast<uint32_t>(load<int8_t>(pair + 1));
    }
    const uint8_t rowA = static_cast<uint8_t>(load<int8_t>(kPortraitOf + (first & 0xFF)));
    const uint8_t rowB = static_cast<uint8_t>(load<int8_t>(kPortraitOf + (other & 0xFF)));
    store<uint32_t>(frame[0], kPortraits);
    const uint32_t entryA = kPortraits + 10 * rowA;
    store<int16_t>(frameB, load<int16_t>(entryA + 6));
    store<int16_t>(frameE, load<int16_t>(entryA + 2));
    store<int16_t>(frameD, load<int16_t>(entryA + 8));
    const uint32_t entryB = load<uint32_t>(frame[0]) + 10 * rowB;
    store<int16_t>(frameC, load<int16_t>(entryB + 4));
    store<int16_t>(frameA, load<int16_t>(entryB));
    if (rowA == 1 || rowA == 3 || rowA == 5 || rowA == 8 || rowA == 10 || rowA == 12) xRow = second ? 55 : 4;

    call_game(kHideSideMarkersB, sideArgument);
    const auto alloc = [](uint32_t x, uint32_t y, int32_t spriteFrame) {
        return call_game<uint32_t>(kSpriteLayerAlloc, 0u, x, y, spriteFrame);
    };
    const uint32_t portrait = alloc(load<uint8_t>(xFirst), 45, load<int16_t>(frameB));
    if (portrait != 0) {
        store<float>(portrait + kSpriteScaleX, load<float>(portrait + kSpriteScaleX) * kStretch / kStretchDivisor);
        store<float>(portrait + kSpriteScaleY, load<float>(portrait + kSpriteScaleY) * kStretch / kStretchDivisor);
    }
    store<uint32_t>(frame[0], xRow & 0xFF);
    alloc(xRow & 0xFF, 42, load<int16_t>(frameE));
    alloc(load<uint32_t>(frame[0]) + load<uint8_t>(kPortraitWidthLayout + 4), 42, load<int16_t>(frameD));
    const int8_t state = load<int8_t>(load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side + kSlotState);
    if (state != kStateEntering) return static_cast<uint32_t>(static_cast<int32_t>(state));
    call_game(kHideSideMarkers, sideArgument);
    alloc(load<uint8_t>(xFourth), 47, load<int16_t>(frameC));
    alloc(load<uint8_t>(xFifth), 42, load<int16_t>(frameA));
    return alloc(load<uint8_t>(xTitle), 49, kTagFrame);
}

// hud_name_entry_setup @0C1077B8: sets up the name-entry screen for `table`. Each side's character starts as its slot
// state code (37 enables the first extra cell) and its button-sequence counter is cleared; the enabled extra cells and
// one of two banners (right-aligned at x 79) get their sprites, then the 32 grid cells are placed on layer 5 at x = 18
// * (index / 8) + 4 (+1 from the third row on), y = 3 * (index % 8) + 12, with the positions computed in the original's
// stack bytes (text_char_grid_cell fills the first two). Last, a side that takes part sets its name character while
// entering, or else (outside state word 5) shows its marker.
void name_entry_setup(uint32_t table, ContextPointer context) {
    constexpr int32_t kBannerRight = 79;
    constexpr int16_t kStateWord8Quiet = 5;
    GuestFrame frame(44);    // six saved registers, pr and 16 bytes of locals
    const uint32_t row = frame[0], column = frame[4], cellX = frame[8], cellY = frame[12];
    const auto slot = [&](uint32_t side) { return load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side; };
    for (uint32_t side = 0; side < 2; ++side) {
        const uint32_t character = table + kTableCharacters + side;
        store<int8_t>(character, load<int8_t>(slot(side) + kSlotState));
        if (load<int8_t>(character) == kCodeA) store<uint32_t>(table + kTableEnableA, 1);
        store<uint8_t>(kSequenceCounters + side, 0);
    }
    if (load<uint32_t>(table + kTableEnableA) == 1) call_game(kSpriteLayerAlloc, 5u, 22u, 9u, 21155u);
    if (load<uint32_t>(kBannerWords) != 0 || load<uint32_t>(kBannerWords + 4) != 0) {
        const int32_t width = load<uint8_t>(kBannerALayout + 4);
        call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(kBannerRight - width), 1u, 16622u);
    } else if (static_cast<uint8_t>(call_game<uint32_t>(kSlotFlagCheck)) == 1) {
        const int32_t width = load<uint8_t>(kBannerBLayout + 4);
        call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(kBannerRight - width), 2u, 21202u);
    }
    if (call_game<int32_t>(kSlotFlagBit6) == 1) {
        call_game(kSpriteLayerAlloc, 5u, 4u, 9u, 21137u);
    } else if (call_game<int32_t>(kSlotFlagBit8) == 1) {
        call_game(kSpriteLayerAlloc, 0u, 4u, 9u, 21159u);
    }

    for (uint32_t index = 0; index < kGridCells; ++index) {
        call_game(kGridCell, index, row, column);
        store<int8_t>(cellX, static_cast<int8_t>(18 * load<int8_t>(row) + 4));
        store<int8_t>(cellY, static_cast<int8_t>(3 * load<int8_t>(column) + 12));
        if (load<int8_t>(row) > 1) store<int8_t>(cellX, static_cast<int8_t>(load<int8_t>(cellX) + 1));
        const int32_t spriteFrame = load<int16_t>(kGridFrames + 2 * index);
        const uint32_t y = load<uint8_t>(cellY);
        call_game(kSpriteLayerAlloc, 5u, static_cast<uint32_t>(load<uint8_t>(cellX)), y, spriteFrame);
    }

    for (uint32_t side = 0; side < 2; ++side) {
        if (load<int8_t>(slot(side) + kSlotActive) != 0 &&
            load<int8_t>(table + kTableCharacters + side) == kStateEntering) {
            call_game(kSetNameChar, table, side);
        } else if (load<int8_t>(slot(side) + kSlotActive) != 0 &&
                   load<int16_t>(match::MatchContext(context).match_state() + kStateWord8) != kStateWord8Quiet) {
            call_game(kMarkerBySlot, static_cast<int32_t>(load<int8_t>(table + kTableCharacters + side)), side);
        }
    }
}

// hud_name_entry_code_flags @0C1079C0: passes a code flag (`bits`, plus bit 3) between the slots of `side` and of the
// other side (the fifth argument). Only in the match record's modes 0 and 1. A side "has the code" when `enabled`
// is 1 and its character is the code 38. In mode 0 such a side's slot takes the flag first. Then, in both modes, if
// it has the code and the other side presses its +4 pad mask, both slots take the flag; otherwise, once the other
// side's flag word holds `bits` and this side presses its own mask, this side's slot takes the flag and the other
// side's character becomes 38. The flag words are replaced, not ORed; every word is read again where the original
// reads it again.
void code_flags(uint32_t table, uint32_t enabled, uint32_t bits, uint32_t side, ContextPointer context) {
    constexpr uint32_t kMatchRecord = 0x0C, kMatchMode = 0x08;
    constexpr uint8_t kModeFirst = 0, kModeSecond = 1;
    constexpr uint32_t kFlagBit3 = 0x8;
    const uint32_t otherSide = stack_argument(0);
    const uint32_t flags = bits | kFlagBit3;
    const auto match_record = [&] { return load<uint32_t>(context.address + kMatchRecord); };
    const auto slot_flags = [&](uint32_t s) { return match_record() + 0x24 + 0x24 * s + kSlotFlags; };
    const auto has_code = [&] { return enabled == 1 && load<int8_t>(table + kTableCharacters + side) == kCodeB; };
    const auto presses_mask = [&](uint32_t s) {
        const uint32_t list = load<uint32_t>(context.address + kSideLists + 4 * s);
        const uint32_t mask = load<uint32_t>(kPadMasks + kPadMaskEntry * load<uint32_t>(list) + kMaskWord4);
        return (load<uint32_t>(context.address + kPadWord3C) & mask) != 0;
    };

    const uint8_t mode = load<uint8_t>(match_record() + kMatchMode);
    if (mode == kModeFirst) {
        if (has_code()) store<uint32_t>(slot_flags(side), flags);
    } else if (mode != kModeSecond) {
        return;
    }
    if (has_code() && presses_mask(otherSide)) {
        store<uint32_t>(slot_flags(side), flags);
        store<uint32_t>(slot_flags(otherSide), flags);
        return;
    }
    if ((load<uint32_t>(slot_flags(otherSide)) & bits) == 0) return;
    if (!presses_mask(side)) return;
    store<uint32_t>(slot_flags(side), flags);
    store<int8_t>(table + kTableCharacters + otherSide, kCodeB);
}

// hud_name_entry_update @0C107B46: the entry update of one side (on confirm, or every frame for a taking-part side
// still entering). The side's character (38 shows the match record's byte +34 instead) goes to its slot and markers;
// with table word +4 set the slot's hold state is checked (sound 310 while held); the character 38 with the side's +4
// mask pressed sets table word +8 and clears +16. A slot in state 37 draws its side flag at random (0 or 1); the slot's
// flag bit 3 is set when the side's button-sequence counter is past 11 (or, in state 3, still below 12). Then the
// two code flags are passed between the sides (bits 256 enabled by word +16, 64 by word +8, the other side pushed as
// the fifth argument twice, the second push on top of the first), bit 6 of the flags raises 0C2855CC, the three
// sound patterns are queued and 0C107A9A plays the confirmation sound (a tail jump). MACL is saved up to that jump,
// as in the original.
void entry_update(uint32_t table, uint32_t side, ContextPointer context) {
    constexpr uint32_t kHoldSound = 310;
    constexpr float kFlagRange = 2.0f;
    constexpr int8_t kStateFlagDraw = 37, kStateThree = 3;
    constexpr uint32_t kCounterLimit = 11, kCounterLimitThree = 12;
    constexpr uint32_t kCodeBitsA = 256, kCodeBitsB = 64;
    constexpr uint32_t kFlagBit3 = 0x8, kFlagBit6 = 0x40;
    const auto slot = [&] { return load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side; };
    {
        SavedMacl macl;          // pushed on entry, popped before the tail jump
        GuestFrame frame(32);    // six saved registers, pr and macl
        const uint32_t otherSide = 1 - side;
        const int32_t current = load<int8_t>(table + kTableCharacters + side);
        const uint32_t shown = current == kCodeB ? load<uint8_t>(load<uint32_t>(context.address + 0x0C) + kMatchByte34)
                                                 : static_cast<uint32_t>(current);
        call_game(kHideSideMarkers, side);
        call_game(kSetSlotValue, side, shown);
        if (load<uint32_t>(table + 4) != 0) {
            call_game(kSlotIsHold, side);
            if (load<uint32_t>(slot() + kSlotHold) == 1) call_game(kPlaySoundEffect, kHoldSound);
        }
        if (load<int8_t>(table + kTableCharacters + side) == kCodeB) {
            const uint32_t list = load<uint32_t>(context.address + kSideLists + 4 * side);
            const uint32_t entry = kPadMasks + multiply_32(kPadMaskEntry, load<uint32_t>(list));
            const uint32_t mask = load<uint32_t>(entry + kMaskWord4);
            if ((load<uint32_t>(context.address + kPadWord3C) & mask) != 0) {
                store<uint32_t>(table + kTableEnableB, 1);
                store<uint32_t>(table + kTableEnableC, 0);
            }
        }
        call_game(kSlotPairUpdate, side);
        call_game(kMarkerBySlot, shown, side);
        if (load<int8_t>(slot() + kSlotState) == kStateFlagDraw) {
            const uint32_t flag = kSideFlags + 4 * side;
            float random;
            {
                PushedWords pushed{flag};
                random = call_game<float>(kRandomFloat);
            }
            store<uint32_t>(flag, op_ftrc(random * kFlagRange));
        }
        const int8_t state = load<int8_t>(slot() + kSlotState);
        const uint32_t counter = load<uint8_t>(kSequenceCounters + side);
        const bool setBit3 = state == kStateThree ? counter < kCounterLimitThree : counter > kCounterLimit;
        if (setBit3) {
            const uint32_t flags = slot() + kSlotFlags;
            store<uint32_t>(flags, load<uint32_t>(flags) | kFlagBit3);
        }
        {
            PushedWords first{otherSide};
            call_game(kCodeFlags, table, load<uint32_t>(table + kTableEnableC), kCodeBitsA, side);
            PushedWords second{otherSide};
            call_game(kCodeFlags, table, load<uint32_t>(table + kTableEnableB), kCodeBitsB, side);
        }
        if ((load<uint32_t>(slot() + kSlotFlags) & kFlagBit6) != 0) store<uint32_t>(kWord2855CC, 1);
        call_game(kQueuePatternF6E6, side, 1u);
        call_game(kQueuePattern7351, side, 2u);
        call_game(kQueuePattern226, side, 1u);
    }
    tail_call_game(kEntryFinish, table, side);
}

// hud_name_entry_frame @0C107CEC: one frame of the name-entry screen for both sides of `table`. A side that is entering
// (state -2) draws its character and moves its cursor with sound; when the state word +8 is zero (apparently two
// players) two sides on the same character are moved apart silently, side 1 first. Then each taking part side runs the
// code sequences (two more when that word is zero), its entry update when it holds confirm (otherwise its stack flag is
// cleared), the button sequence, and draws its character, name tag and label. The enabled extra cells get
// their marks, the title shows when both sides take part, and when both flags are still set the match state's word +28
// is cleared. The pointers pushed around two of the cursor calls and the flag words mirror the original's stack; MACL
// is saved across the function, as in the original.
void name_entry_frame(uint32_t table, ContextPointer context) {
    constexpr int32_t kHudWidth = 80;
    SavedMacl macl;          // pushed on entry, popped on exit
    GuestFrame frame(44);    // six saved registers, pr, macl and three local words
    const uint32_t confirmed = frame[4];   // u32 per side
    const auto slot = [&](uint32_t side) { return load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side; };
    const auto character = [&](uint32_t side) { return table + kTableCharacters + side; };
    const auto move_cursor = [&](uint32_t side, uint32_t sound) {
        return static_cast<uint8_t>(call_game<uint32_t>(kGridCursorStep, table, side, sound));
    };

    for (uint32_t side = 0; side < 2; ++side) {
        const uint32_t record = slot(side);
        if (load<int8_t>(record + kSlotState) != kStateEntering || load<int8_t>(record + kSlotActive) == 0) continue;
        call_game(kDrawEntryCharacter, table, 0u, static_cast<int32_t>(load<int8_t>(character(side))), side);
        PushedWords pushed{character(side)};
        store<uint8_t>(character(side), move_cursor(side, 1));
    }

    if (load<int16_t>(match::MatchContext(context).match_state() + kStateWord8) == 0 &&
        load<int8_t>(character(0)) == load<int8_t>(character(1))) {
        if (const uint32_t record = slot(1);
            load<int8_t>(record + kSlotActive) != 0 && load<int8_t>(record + kSlotState) == kStateEntering) {
            store<uint8_t>(character(1), move_cursor(1, 0));
        }
        if (const uint32_t record = slot(0);
            load<int8_t>(record + kSlotActive) != 0 && load<int8_t>(record + kSlotState) == kStateEntering) {
            PushedWords pushed{character(0)};
            store<uint8_t>(character(0), move_cursor(0, 0));
        }
    }

    for (uint32_t side = 0; side < 2; ++side) {
        store<uint32_t>(confirmed + 4 * side, 1);
        if (load<int8_t>(slot(side) + kSlotActive) == 0) continue;
        if (load<int8_t>(slot(side) + kSlotState) == kStateEntering) {
            call_game(kCodeSequence0, table, side);
            if (load<int16_t>(match::MatchContext(context).match_state() + kStateWord8) == 0) {
                call_game(kCodeSequence1, table, side);
                call_game(kCodeSequence3, table, side);
            }
            const uint32_t confirmMask = logical_shift(kConfirmBit, 16 * side);
            if ((load<uint32_t>(context.address + kPadWord) & confirmMask) != 0) {
                call_game(kUpdateEntry, table, side);
            } else {
                store<uint32_t>(confirmed + 4 * side, 0);
            }
            const uint32_t list = load<uint32_t>(context.address + kSideLists + 4 * side);
            const uint32_t counter = kSequenceCounters + side;
            const uint32_t entry = kPadMasks + multiply_32(kPadMaskEntry, load<uint32_t>(list));
            const uint32_t step = load<uint8_t>(counter) & 3;
            const uint32_t mask = load<uint32_t>(entry + 4 * load<uint8_t>(kSequenceDirections + step));
            if ((load<uint32_t>(context.address + kPadWord) & mask) != 0) {
                store<int8_t>(counter, static_cast<int8_t>(load<int8_t>(counter) + 1));
            }
        }
        call_game(kDrawEntryCharacter, table, 1u, static_cast<int32_t>(load<int8_t>(character(side))), side);
        const int32_t shown = load<int8_t>(character(side));
        const uint32_t tag = shown == kCodeB ? load<uint8_t>(load<uint32_t>(context.address + 0x0C) + kMatchByte34)
                                             : static_cast<uint32_t>(shown);
        call_game(kDrawNameTag, tag, side);
        call_game(kPlaceEntryLabel, side);
    }

    if (load<uint32_t>(table + kTableEnableA) == 1) call_game(kSpriteLayerAlloc, 5u, 22u, 9u, 21155u);
    if (load<uint32_t>(table + kTableEnableB) == 1) {
        call_game(kSpriteLayerAlloc, 5u, 4u, 9u, 21137u);
    } else if (load<uint32_t>(table + kTableEnableC) == 1) {
        call_game(kSpriteLayerAlloc, 5u, 4u, 9u, 21159u);
    }
    const uint32_t record = load<uint32_t>(context.address + 0x0C);
    store<uint32_t>(frame[0], record);
    if (load<int8_t>(record + 0x24 + kSlotActive) != 0 && load<int8_t>(record + 0x48 + kSlotActive) != 0) {
        const int32_t width = load<uint8_t>(kTitleLayout + 4);
        call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>((kHudWidth - width) / 2), 49u, 21203u);
    }
    if (load<uint32_t>(confirmed) != 0 && load<uint32_t>(confirmed + 4) != 0) {
        store<uint32_t>(match::MatchContext(context).match_state() + kStateWord28, 0);
    }
}

// hud_name_entry_auto_side @0C107F22: the frame after hud_name_entry_frame. For each side still entering: a taking-part
// side gets its entry update; when the state word +8 is non-zero (apparently a one-player match) the other side picks a
// random character value 0..32 (stepped on, wrapping after 32, when it equals the opponent slot's state byte) for its
// slot, after side 0 has, if side 1 takes part, set up sprite layer 0 and side 1's slot from its character. The
// original keeps 32.0 in fr15 (restored on exit; no callee reads it).
void name_entry_auto_side(uint32_t table, ContextPointer context) {
    constexpr float kRandomRange = 32.0f;
    constexpr int32_t kLastValue = 32;
    GuestFrame frame(32);    // six saved registers, fr15 and pr
    const auto slot = [&](uint32_t side) { return load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side; };
    for (uint32_t side = 0; side < 2; ++side) {
        if (load<int8_t>(slot(side) + kSlotState) != kStateEntering) continue;
        if (load<int8_t>(slot(side) + kSlotActive) != 0) {
            call_game(kUpdateEntry, table, side);
            continue;
        }
        if (load<int16_t>(match::MatchContext(context).match_state() + kStateWord8) == 0) continue;
        if (side == 0 && load<int8_t>(slot(1) + kSlotActive) != 0) {
            {
                PushedWords pushed{45u};
                call_game(kSpriteSetFields, 0u, 37u, 36u, 48u);
            }
            call_game(kSetSlotValue, 1u, static_cast<int32_t>(load<int8_t>(table + kTableCharacters + 1)));
            call_game(kMarkerBySlot, static_cast<int32_t>(load<int8_t>(table + kTableCharacters + 1)), 1u);
            call_game(kEntryFinish, table, side);
        }
        int32_t value = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomFloat) * kRandomRange));
        const uint32_t opponentState = side == 0 ? slot(1) + kSlotState : slot(0) + kSlotState;
        if (load<int8_t>(opponentState) == value) {
            ++value;
            if (value > kLastValue) value = 0;
        }
        call_game(kSetSlotValue, side, value);
        call_game(kSlotPairUpdate, side);
    }
}

// hud_name_grid_cursor_step @0C1083B8: returns the character under the cursor after this frame's move of `side` (a
// signed byte), or the current one when the pad gives no move. A move plays sound 287 when `sound` is 1. Moving
// vertically onto or within the gap column picks 37 or 38 by the enable words; otherwise the row wraps over 0..3 and
// the column over -1..7, and landing on the gap column yields 37 (row 1 with word +0 set) or 38 (row 0 with word +8 or
// +16 set), or else skips it. The row and column live in stack bytes (written by text_char_grid_cell), next to the
// limits the original keeps there; MACL is saved across the function, as in the original.
int32_t grid_cursor_step(uint32_t table, uint32_t side, uint32_t sound, ContextPointer context) {
    SavedMacl macl;          // pushed on entry, popped on exit
    GuestFrame frame(64);    // six saved registers, pr, macl and 32 bytes of locals
    const uint32_t column = frame[0], row = frame[4];
    const uint32_t wrapColumnLow = frame[8], wrapRowLow = frame[16], wrapRowHigh = frame[20];
    const uint32_t wrapColumnHigh = frame[24], wrapColumnGap = frame[28];
    store<uint32_t>(frame[12], sound);
    store<int8_t>(wrapRowHigh, 0);
    store<int8_t>(wrapRowLow, kLastRow);
    store<int8_t>(wrapColumnHigh, 0);
    store<int8_t>(wrapColumnGap, kGapColumn);
    store<int8_t>(wrapColumnLow, kLastColumn);

    const int32_t sideIndex = static_cast<int8_t>(side);
    const uint32_t list = load<uint32_t>(context.address + kSideLists + 4 * static_cast<uint32_t>(sideIndex));
    const int32_t current = load<int8_t>(table + kTableCharacters + static_cast<uint32_t>(sideIndex));
    call_game(kGridCell, current, row, column);

    const auto pressed = [&](uint32_t mask) {
        const uint32_t entry = kPadMasks + multiply_32(load<uint32_t>(list), kPadMaskEntry);
        return (load<uint32_t>(context.address + kPadWord) & load<uint32_t>(entry + mask)) != 0;
    };
    int32_t rowStep = 0, columnStep = 0;
    if (pressed(kMaskRowDown)) {
        rowStep = -1;
    } else if (pressed(kMaskRowUp)) {
        rowStep = 1;
    }
    if (pressed(kMaskColumnDown)) {
        columnStep = -1;
    } else if (pressed(kMaskColumnUp)) {
        columnStep = 1;
    }
    if (rowStep == 0 && columnStep == 0) return current;
    if (load<uint32_t>(frame[12]) == 1) call_game(kPlaySoundEffect, kMoveSound);

    if (columnStep == 0) {
        if (current == kCodeA) {
            if (load<uint32_t>(table + kTableEnableC) != 0) return kCodeB;
            return load<uint32_t>(table + kTableEnableB) == 0 ? kCodeA : kCodeB;
        }
        if (current == kCodeB) return load<uint32_t>(table + kTableEnableA) == 1 ? kCodeA : kCodeB;
    }

    store<int8_t>(row, static_cast<int8_t>(load<int8_t>(row) + rowStep));
    store<int8_t>(column, static_cast<int8_t>(load<int8_t>(column) + columnStep));
    if (const int8_t r = load<int8_t>(row); r < 0) {
        store<int8_t>(row, load<int8_t>(wrapRowLow));
    } else if (r > kLastRow) {
        store<int8_t>(row, load<int8_t>(wrapRowHigh));
    }
    if (const int8_t c = load<int8_t>(column); c < kGapColumn) {
        store<int8_t>(column, load<int8_t>(wrapColumnLow));
    } else if (c > kLastColumn) {
        store<int8_t>(column, load<int8_t>(wrapColumnGap));
    }

    if (load<int8_t>(column) == kGapColumn) {
        if (load<uint32_t>(table + kTableEnableA) != 0 && load<int8_t>(row) == 1) return kCodeA;
        if (load<int8_t>(row) == 0 &&
            (load<uint32_t>(table + kTableEnableC) != 0 || load<uint32_t>(table + kTableEnableB) != 0)) {
            return kCodeB;
        }
        // The gap cell is not available here: step once more in the same direction.
        store<int8_t>(column, static_cast<int8_t>(load<int8_t>(column) + columnStep));
    }
    if (load<int8_t>(column) < 0) store<int8_t>(column, load<int8_t>(wrapColumnLow));
    if (load<int8_t>(column) > kLastColumn) store<int8_t>(column, load<int8_t>(wrapColumnHigh));
    const int32_t cell = load<int8_t>(row) * static_cast<int32_t>(kGridColumns) + load<int8_t>(column);
    return load<int32_t>(kCharacterGrid + 4 * static_cast<uint32_t>(cell));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C1074F2, hud_draw_name_tag, game::hud::draw_name_tag)
VS2_GAME_FUNCTION(0x0C1077B8, hud_name_entry_setup, game::hud::name_entry_setup)
VS2_GAME_FUNCTION(0x0C1079C0, hud_name_entry_code_flags, game::hud::code_flags)
VS2_GAME_FUNCTION(0x0C107B46, hud_name_entry_update, game::hud::entry_update)
VS2_GAME_FUNCTION(0x0C107CEC, hud_name_entry_frame, game::hud::name_entry_frame)
VS2_GAME_FUNCTION(0x0C107F22, hud_name_entry_auto_side, game::hud::name_entry_auto_side)
VS2_GAME_FUNCTION(0x0C1083B8, hud_name_grid_cursor_step, game::hud::grid_cursor_step)
