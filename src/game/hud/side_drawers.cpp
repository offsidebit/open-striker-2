// Two of the per-side drawers picked by hud_draw_side_panels: the "status"
// drawer (sub_0c09b1dc), which shows the panel's countdown in seconds and a
// marker bar for the side, and the "slot" drawer (sub_0c09b67c), which
// updates the side's cell state words in the panel record and then hands
// over to one of two cell drawers, the second of which (the paired cells,
// hud_draw_slot_cell_sprites) is also here.
//
// Both run on the match controller (the context pointer) and take the HUD
// panel record, the side (0 or 1, as a byte) and the panel kind (a byte).
// The side's slot record of the match record holds a state code at +8 that
// selects a pair of player indices from the table at 0C17ADBE (three bytes per
// state); the rank table at 0C17AD74 orders them.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

// Game functions called from here.
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;      // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kDrawNumberRow = 0x0C0E8BF2;         // hud_draw_number_row(a, value, b, layer, [stack] x, y, frame)
constexpr uint32_t kHideMeterText = 0x0C09B44C;         // hud_hide_meter_text(slot)
constexpr uint32_t kDrawMeterBar = 0x0C09B3B4;          // hud_draw_marker_pair(side, a, column, b, [stack] column)
constexpr uint32_t kDrawStatusCells = 0x0C09C424;       // (panel, side, mode)
constexpr uint32_t kDrawCellsPlain = 0x0C09BD68;        // (panel, side, kind)
constexpr uint32_t kDrawCellsPaired = 0x0C09B8F2;       // (panel, side, kind, first, [stack] second)

// Word added to the y coordinate of every HUD row (read through its getter
// engine_word_0c362308_get in the original, a plain load).
constexpr uint32_t kScreenOriginY = 0x0C362308;

// Per-state pairs of player indices (three bytes per state code) and the rank
// of each index, which decides which of the pair is shown first.
constexpr uint32_t kStatePairs = 0x0C17ADBE;
constexpr uint32_t kIndexRank = 0x0C17AD74;

// Match controller fields.
constexpr uint32_t kTeams = 0x4C;                // team record pointers, one per side
constexpr uint32_t kSideLists = 0x5C;            // per side: pointer to a word indexing kMaskTable
constexpr uint32_t kMatchState = 0x34;           // match state record
constexpr uint32_t kHighlightMask = 0x44;        // word ANDed with the side's mask table entry

// Match state record fields.
constexpr uint32_t kStateSubstate = 0x10;        // s16
constexpr uint32_t kStateWord8 = 0x08;           // s16, tested in sub-state 17
constexpr uint32_t kStateTimer = 0x20;           // word: frame counter of the state

// Slot record fields (match::SlotRecord).
constexpr uint32_t kSlotState = 0x08;            // s8 state code
constexpr uint32_t kSlotWord20 = 0x14;           // word: 1 forces the plain cells
constexpr uint32_t kSlotByte24 = 0x18;           // u8: 1 lets the highlight through

// Team record fields.
constexpr uint32_t kTeamFlip = 285;              // s8: 0/1, which of the pair goes first
constexpr uint32_t kTeamIndexA = 286;            // s8
constexpr uint32_t kTeamIndexB = 287;            // s8
constexpr uint32_t kTeamMode = 168;              // word: 1 selects the paired update
constexpr uint32_t kTeamWord188 = 188;           // word
constexpr uint32_t kTeamCell181 = 181;           // s8: index of the selected bar cell

// Panel record fields.
constexpr uint32_t kPanelTimer = 0x00;           // word: countdown in frames
constexpr uint32_t kPanelValue = 0x04;           // word: panel kind / player count
constexpr uint32_t kPanelSideFlag = 0x10;        // word per side
constexpr uint32_t kPanelSideWord40 = 0x28;      // word per side
constexpr uint32_t kPanelSideWord48 = 0x30;      // word per side
constexpr uint32_t kPanelSideCells = 0x38;       // two words per side
constexpr uint32_t kPanelSprites = 0x48;         // three 0x20-byte sprite records per side
constexpr uint32_t kSideSpritesStride = 96;
constexpr uint32_t kSpriteRecordBytes = 32;
constexpr uint32_t kSpriteWord24 = 24;           // word: 0 or 20 tested

// Side masks: one 44-byte entry per value of the side list word.
constexpr uint32_t kMaskTable = 0x0C192EDC;
constexpr uint32_t kMaskEntryBytes = 44;

constexpr int32_t kStateForcePlain = 37;         // slot state code that always takes the plain cells
constexpr uint32_t kSideRowWidth = 48;           // x distance between the two sides' rows

uint32_t slot_address(ContextPointer context, uint32_t side) {
    return match::MatchRecord(context).slot_at(side);
}

uint32_t match_state(ContextPointer context) { return match::MatchContext(context).match_state(); }

// Rank of player index `index` (a byte).
uint32_t index_rank(int8_t index) { return load<uint8_t>(kIndexRank + static_cast<uint8_t>(index)); }

// The original's test before both cell drawers: the plain one is used for
// state 37, or when the side's slot word +0x14 (re-read each time) is 1.
bool use_plain_cells(ContextPointer context, uint32_t side, uint32_t state) {
    return state == kStateForcePlain || load<int32_t>(slot_address(context, side) + kSlotWord20) == 1;
}

}  // namespace

// hud_draw_side_status: the status drawer. Shows the panel timer in seconds next to
// the side's row, then either the status cells (state 37, or slot word +0x14
// = 1) or, after hiding the meter text, the side's meter bar: highlighted
// when the side's mask entry meets the controller's mask and slot byte +0x18
// is 1, while the state timer is in the first half of a 40-frame period, at
// state timer 190, or in sub-state 2 with panel value 52; in the second
// half of the period it is drawn plain. Side 0 also counts the panel timer
// down, stopping at zero.
void draw_side_status(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t kindArgument) {
    constexpr uint32_t kTimerLayerFrame = 19405, kNumberFrame = 19378;
    constexpr uint32_t kRowX = 4, kRowY = 53, kNumberY = 54, kNumberXExtra = 5;
    constexpr uint32_t kNumberXOffset = 0x0C1A716A;    // u8 layout byte
    constexpr int32_t kFramesPerSecond = 60, kBlinkPeriod = 40, kBlinkHalf = 20, kStateTimerHighlight = 190;
    constexpr int16_t kSubstateHighlight = 2;
    constexpr int32_t kPanelValueHighlight = 52;

    const SavedMacl savedMacl;     // pushed on entry, popped on exit
    GuestFrame frame(52);          // six saved registers, pr, MACL and 20 bytes of locals
    const uint32_t side = sideArgument & 0xFF;
    const uint32_t kind = kindArgument & 0xFF;

    const uint32_t state = static_cast<uint8_t>(load<int8_t>(slot_address(context, side) + kSlotState));
    const uint32_t team = load<uint32_t>(context.address + kTeams + 4 * side);
    uint32_t flip = static_cast<uint8_t>(load<int8_t>(team + kTeamFlip));
    const uint32_t pair = kStatePairs + 3 * state;
    const int8_t first = load<int8_t>(pair), second = load<int8_t>(pair + 1);
    uint32_t shown, other;
    if (index_rank(first) > index_rank(second)) {
        shown = static_cast<uint8_t>(first);
        other = static_cast<uint8_t>(second);
    } else {
        shown = static_cast<uint8_t>(second);
        other = static_cast<uint8_t>(first);
        flip ^= 1;
    }

    const uint32_t rowX = kSideRowWidth * side;
    call_game(kSpriteLayerAlloc, kind, rowX + kRowX, load<uint32_t>(kScreenOriginY) + kRowY, kTimerLayerFrame);
    const uint32_t numberX = rowX + load<uint8_t>(kNumberXOffset) + kNumberXExtra;
    const uint32_t numberY = load<uint32_t>(kScreenOriginY) + kNumberY;
    const int32_t seconds = game_div(load<int32_t>(panel + kPanelTimer), kFramesPerSecond);
    {
        GuestFrame stackArguments(12);
        store<uint32_t>(stackArguments[0], numberX);
        store<uint32_t>(stackArguments[4], numberY);
        store<uint32_t>(stackArguments[8], kNumberFrame);
        call_game(kDrawNumberRow, 1u, static_cast<uint32_t>(seconds), 1u, kind);
    }

    if (use_plain_cells(context, side, state)) {
        call_game(kDrawStatusCells, context, panel, sideArgument, 2u);
    } else {
        call_game(kHideMeterText, side);
        const uint32_t list = load<uint32_t>(context.address + kSideLists + 4 * side);
        const uint32_t mask = load<uint32_t>(kMaskTable + multiply_32(load<uint32_t>(list), kMaskEntryBytes));
        const auto state_timer_phase = [context] {
            return game_mod(load<int32_t>(match_state(context) + kStateTimer), kBlinkPeriod);
        };
        bool highlight = (mask & load<uint32_t>(context.address + kHighlightMask)) != 0 &&
                         load<uint8_t>(slot_address(context, side) + kSlotByte24) == 1;
        if (!highlight) {
            highlight = state_timer_phase() < kBlinkHalf ||
                        load<int32_t>(match_state(context) + kStateTimer) == kStateTimerHighlight ||
                        (load<int16_t>(match_state(context) + kStateSubstate) == kSubstateHighlight &&
                         load<int32_t>(panel + kPanelValue) == kPanelValueHighlight);
        }
        if (highlight) {
            GuestFrame stackArgument(4);
            store<uint32_t>(stackArgument[0], 1 - flip);
            call_game(kDrawMeterBar, side, shown, flip, other);
        } else if (state_timer_phase() >= kBlinkHalf) {
            GuestFrame stackArgument(4);
            store<uint32_t>(stackArgument[0], 1u);
            call_game(kDrawMeterBar, side, shown, 1u, other);
        }
    }

    if (side == 0) {
        const int32_t timer = load<int32_t>(panel + kPanelTimer) - 1;
        store<int32_t>(panel + kPanelTimer, timer);
        if (timer <= 0) store<int32_t>(panel + kPanelTimer, 0);
    }
}

// hud_draw_side_slot: the slot drawer. From the sub-state and the side's team
// record it sets the side's flag (+0x10), its two words +0x28/+0x30 and its
// two cell words (+0x38) in the panel record, then draws the cells: plain
// (state 37 or slot word +0x14 = 1, as a tail call) or paired with the two
// players of the side's state pair picked by the team's index byte +286.
void draw_side_slot(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t kindArgument) {
    constexpr int32_t kTeamModePaired = 1;
    constexpr int32_t kSpriteWordBlank = 0, kSpriteWordFull = 20;
    constexpr uint32_t kCellOn = 1, kCellFull = 3, kCellHalf = 2;
    constexpr uint32_t kFrameBytes = 52;    // six saved registers, pr and 24 bytes of locals

    const uint32_t side = sideArgument & 0xFF;
    const uint32_t team = load<uint32_t>(context.address + kTeams + 4 * side);
    const uint32_t state = static_cast<uint8_t>(load<int8_t>(slot_address(context, side) + kSlotState));
    const uint32_t flip = static_cast<uint8_t>(load<int8_t>(team + kTeamFlip));
    const uint32_t indexA = static_cast<uint8_t>(load<int8_t>(team + kTeamIndexA));
    const uint32_t indexB = static_cast<uint8_t>(load<int8_t>(team + kTeamIndexB));
    const uint32_t pair = kStatePairs + 3 * state;
    const int8_t pairFirst = load<int8_t>(pair + indexA);
    const int8_t pairSecond = load<int8_t>(pair + (indexA ^ 1));

    const uint32_t sideFlag = panel + kPanelSideFlag + 4 * side;
    const uint32_t word40 = panel + kPanelSideWord40 + 4 * side;
    const uint32_t word48 = panel + kPanelSideWord48 + 4 * side;
    const uint32_t cells = panel + kPanelSideCells + 8 * side;
    // The reset most branches apply: both words cleared, cells (1, 3).
    const auto reset_side = [&] {
        store<uint32_t>(word48, 0);
        store<uint32_t>(word40, 0);
        store<uint32_t>(cells, kCellOn);
        store<uint32_t>(cells + 4, kCellFull);
    };

    // The paired cells get the pair entry picked by index A first and the
    // other one as the stack argument (both sign-extended bytes).
    const auto draw_paired_cells = [&] {
        GuestFrame stackArgument(4);
        store<uint32_t>(stackArgument[0], static_cast<uint32_t>(static_cast<int32_t>(pairSecond)));
        call_game(kDrawCellsPaired, context, panel, sideArgument, kindArgument,
                  static_cast<uint32_t>(static_cast<int32_t>(pairFirst)));
    };

    {
        GuestFrame frame(kFrameBytes);
        const int16_t substate = load<int16_t>(match_state(context) + kStateSubstate);
        bool update = true;
        if (substate == 17) {
            update = false;
            if (load<int16_t>(match_state(context) + kStateWord8) == 0) {
                reset_side();
                store<uint32_t>(sideFlag, 1);
            }
        } else if (substate == 14 || substate == 16) {
            update = false;
            reset_side();
            store<uint32_t>(sideFlag, 1);
        } else if (substate == 1 || substate == 11 || substate == 10) {
            store<uint32_t>(sideFlag, 1);
        }

        if (update) {
            if (load<int32_t>(team + kTeamMode) == kTeamModePaired) {
                if (indexA != indexB) {
                    store<uint32_t>(word40, 0);
                    store<uint32_t>(cells, kCellOn);
                    store<uint32_t>(cells + 4, indexB == flip ? kCellHalf : kCellFull);
                    store<uint32_t>(word48, indexA == flip ? 0 : 1);
                }
                store<uint32_t>(sideFlag, 1);
            } else if (load<int32_t>(sideFlag) == 1 &&
                       (load<uint32_t>(team + kTeamWord188) == 0 || load<uint32_t>(word48) == 0)) {
                reset_side();
                store<uint32_t>(sideFlag, 0);
                if (use_plain_cells(context, side, state)) {
                    call_game(kDrawCellsPlain, context, panel, sideArgument, kindArgument);
                } else {
                    draw_paired_cells();
                }
            } else if (load<int32_t>(word48) == 1) {
                const int32_t cell = load<int8_t>(team + kTeamCell181);
                const uint32_t sprite = panel + kPanelSprites + kSideSpritesStride * side +
                                        static_cast<uint32_t>(cell) * kSpriteRecordBytes;
                if (load<int32_t>(sprite + kSpriteWord24) == kSpriteWordBlank) {
                    store<uint32_t>(cells, kCellOn);
                } else if (load<int32_t>(sprite + kSpriteWord24) == kSpriteWordFull) {
                    store<uint32_t>(cells, kCellFull);
                }
            }
        }
    }

    // The cells are drawn once more in any case; the plain drawer is reached
    // by a tail jump after the frame is popped.
    if (use_plain_cells(context, side, state)) {
        tail_call_game(kDrawCellsPlain, context, panel, sideArgument, kindArgument);
        return;
    }
    GuestFrame frame(kFrameBytes);
    draw_paired_cells();
}

// hud_draw_slot_cell_sprites: the paired cell drawer. Draws the two players
// of the side's state pair (`firstArgument` and the stack argument, player
// indices) as two cells, each a player frame on `layer` with a marker frame
// on `layer + 1` under it.
//
// The cells come from two frame sets: set A (player frames 0C134822, state
// markers 0C192E8C) and set B (player frames 0C1347CE, state markers
// 0C192EA0). Team bytes +288/+289/+286 pick the set of the first cell and
// the columns: when +289 matches both +288 and +286, or neither, the first
// cell uses set A; otherwise set B. The second cell always uses the other set
// with that set's blank marker (the state 9 entry). The cell drawn from set A
// is centred on its marker.
//
// When the flip byte +285 differs from +286, the first cell blinks: in the
// second half of every 40 counts of the word at 0C2CB0E8 it shows its
// player's alternate frame (+2) and the blank marker. When they match, the
// second cell shows its player's alternate frame instead.
//
// Before placing the cells, a panel value above zero sets the words of layers
// 2 and 3 (a quarter of the screen origin plus 13 down); otherwise the layer
// flags are cleared.
void draw_slot_cell_sprites(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t layerArgument,
                            uint32_t firstArgument) {
    constexpr uint32_t kGetSlotState = 0x0C0AC750;      // match_get_slot_state(side)
    constexpr uint32_t kSetLayerWords = 0x0C122E6A;     // sprite_layer_set_words(layer, a, b, c, [stack] d)
    constexpr uint32_t kClearLayerFlags = 0x0C0E8BD0;   // hud_clear_layer_flags()
    constexpr uint32_t kFrameBytes = 84;                // six saved registers, pr and 56 bytes of locals

    // Frame tables.
    constexpr uint32_t kPlayerRows = 0x0C134758;        // u8 per player index: row of the player frame tables
    constexpr uint32_t kPlayerRowBytes = 6;             // s16 frames: +0 normal, +2 alternate
    constexpr uint32_t kAlternateFrame = 2;
    constexpr uint32_t kPlayerFramesA = 0x0C134822, kPlayerFramesB = 0x0C1347CE;
    constexpr uint32_t kMarkerFramesA = 0x0C192E8C, kMarkerFramesB = 0x0C192EA0;   // s16 per slot state
    constexpr uint32_t kBlankMarker = 2 * 9;            // the state 9 entry
    constexpr uint32_t kLayout = 0x0C1A2A98;            // 6 bytes per frame: +4 width
    constexpr uint32_t kLayoutEntryBytes = 6, kLayoutWidth = 4;
    constexpr uint32_t kFrameIndexMask = 0xBFFF;

    // Layout.
    constexpr uint32_t kSideCellX = 0x0C192E78;         // word per side
    constexpr uint32_t kColumnOffsets = 0x0C192E80;     // three words: x of the columns from the side's x
    constexpr uint32_t kCellsY = 54;
    constexpr uint32_t kLayerWordsY = 13;
    constexpr uint32_t kLayerWordsLayerA = 2, kLayerWordsLayerB = 3, kLayerWordsC = 19;

    // Team record bytes compared to choose the frame set and the columns.
    constexpr uint32_t kTeamByte288 = 288, kTeamByte289 = 289;

    constexpr uint32_t kBlinkCounter = 0x0C2CB0E8;
    constexpr uint32_t kBlinkPeriod = 40, kBlinkOnCounts = 20;

    // Sprite flags (+0x34): bits 14-15 cleared, then bit 15 set.
    constexpr uint32_t kSpriteFlags = 0x34, kSpriteKeepMask = 0xFFFF3FFF, kSpriteFlag = 0x8000;

    const uint32_t second = static_cast<uint8_t>(stack_argument<int8_t>(0));
    GuestFrame frame(kFrameBytes);
    const uint32_t side = sideArgument & 0xFF;
    const uint32_t layer = layerArgument & 0xFF;
    const uint32_t team = load<uint32_t>(context.address + kTeams + 4 * side);
    const uint8_t byte288 = load<uint8_t>(team + kTeamByte288);
    const uint8_t flip = load<uint8_t>(team + kTeamFlip);
    const uint8_t indexA = load<uint8_t>(team + kTeamIndexA);
    const uint8_t byte289 = load<uint8_t>(team + kTeamByte289);

    // The side goes in as a sign-extended byte; the state comes back as one.
    const uint32_t sideByte = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(side)));
    const int32_t state = static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, sideByte));
    const uint32_t firstRow = kPlayerRowBytes * load<uint8_t>(kPlayerRows + (firstArgument & 0xFF));
    const uint32_t secondRow = kPlayerRowBytes * second;

    // Both cells share one row, whose y wraps to a byte before the one is added.
    const uint32_t cellsY = static_cast<uint8_t>(load<uint32_t>(kScreenOriginY) + kCellsY) + 1;
    const bool blinkOff = game_umod(load<uint32_t>(kBlinkCounter), kBlinkPeriod) >= kBlinkOnCounts;

    const bool firstUsesSetA = (byte289 == byte288) == (byte289 == indexA);
    const bool flipMatches = flip == indexA;
    const uint32_t outerColumn = byte289 == byte288 ? 2 : 1;
    const uint32_t firstColumn = byte289 == indexA ? 0 : outerColumn;
    const uint32_t secondColumn = byte289 == indexA ? outerColumn : 0;
    const uint32_t sideX = load<uint32_t>(kSideCellX + 4 * side);
    const uint32_t firstX = static_cast<uint8_t>(sideX + load<uint32_t>(kColumnOffsets + 4 * firstColumn));
    const uint32_t secondX = static_cast<uint8_t>(sideX + load<uint32_t>(kColumnOffsets + 4 * secondColumn));

    const uint32_t firstPlayers = firstUsesSetA ? kPlayerFramesA : kPlayerFramesB;
    const uint32_t firstMarkers = firstUsesSetA ? kMarkerFramesA : kMarkerFramesB;
    const uint32_t secondPlayers = firstUsesSetA ? kPlayerFramesB : kPlayerFramesA;
    const uint32_t secondMarkers = firstUsesSetA ? kMarkerFramesB : kMarkerFramesA;

    const bool firstBlinksOff = !flipMatches && blinkOff;
    const int16_t firstPlayer = load<int16_t>(firstPlayers + firstRow + (firstBlinksOff ? kAlternateFrame : 0));
    const int16_t firstMarker = load<int16_t>(
        firstMarkers + (firstBlinksOff ? kBlankMarker : static_cast<uint32_t>(2 * state)));
    const int16_t secondPlayer = load<int16_t>(secondPlayers + secondRow + (flipMatches ? kAlternateFrame : 0));
    const int16_t secondMarker = load<int16_t>(secondMarkers + kBlankMarker);

    const auto frame_width = [](int16_t frameNumber) -> int32_t {
        const uint32_t index = static_cast<uint16_t>(frameNumber) & kFrameIndexMask;
        return load<uint8_t>(kLayout + kLayoutEntryBytes * index + kLayoutWidth);
    };
    // The set A player frame is centred on its marker (halved towards zero).
    int32_t firstCentring = 0, secondCentring = 0;
    if (firstUsesSetA) {
        firstCentring = (frame_width(firstMarker) - frame_width(firstPlayer)) / 2;
    } else {
        secondCentring = (frame_width(secondMarker) - frame_width(secondPlayer)) / 2;
    }

    if (load<int32_t>(panel + kPanelValue) > 0) {
        // The first pushed word stays on the stack through the second call.
        const PushedWords wordsA{static_cast<uint32_t>((load<int32_t>(kScreenOriginY) >> 2) + kLayerWordsY)};
        call_game(kSetLayerWords, kLayerWordsLayerA, 0u, 0u, kLayerWordsC);
        const PushedWords wordsB{static_cast<uint32_t>((load<int32_t>(kScreenOriginY) >> 2) + kLayerWordsY)};
        call_game(kSetLayerWords, kLayerWordsLayerB, 0u, 0u, kLayerWordsC);
    } else {
        call_game(kClearLayerFlags);
    }

    // Every placed sprite is flagged, as long as the drawing layer is not 0.
    const auto place = [&](uint32_t spriteLayer, uint32_t x, int16_t frameNumber) {
        const uint32_t sprite = call_game<uint32_t>(kSpriteLayerAlloc, spriteLayer, x, cellsY,
                                                    static_cast<uint32_t>(static_cast<int32_t>(frameNumber)));
        if (layer != 0 && sprite != 0) {
            const uint32_t flags = load<uint32_t>(sprite + kSpriteFlags);
            store<uint32_t>(sprite + kSpriteFlags, (flags & kSpriteKeepMask) | kSpriteFlag);
        }
    };
    place(layer, firstX + static_cast<uint32_t>(firstCentring), firstPlayer);
    place(layer, secondX + static_cast<uint32_t>(secondCentring), secondPlayer);
    place(layer + 1, firstX, firstMarker);
    place(layer + 1, secondX, secondMarker);
}

// hud_slide_panel_slots: slides the panel's two slot sprites (layers 2 and 3) while
// its value (+4, counted down here) is in 10..42: 2 units per frame up
// while it is above 26, down otherwise, never below the rest position 0.
// Below 26 the bar layout is drawn. When the count runs out the panel is
// reset - value and both offsets zeroed, its slots redrawn - and the layers
// put back in place.
void slide_panel_slots(ContextPointer context, uint32_t panel) {
    constexpr uint32_t kOffset = 28;          // float: vertical offset of the slot sprites
    constexpr uint32_t kOffset24 = 24;        // float, reset with it
    constexpr int32_t kSlideFirst = 10, kSlideLast = 42, kSlideUpAbove = 26;
    constexpr float kSlideStep = 2.0f;
    constexpr uint32_t kLayerA = 2, kLayerB = 3;
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;     // gfx_set_slot_position(layer, x, y)
    constexpr uint32_t kDrawBarLayout = 0x0C09C0AA;       // hud_draw_bar_layout(context, panel)
    constexpr uint32_t kRedrawSlots = 0x0C09B0C4;         // hud_panel_redraw_slots(panel)
    constexpr uint32_t kNoop = 0x0C116BE4;                // util_noop_0c116be4 (empty stub)
    constexpr uint32_t kClearLayerFlags = 0x0C122C3C;     // sprite_layer_clear_flag0_all(layer)
    constexpr uint32_t kScreenOriginYGetter = 0x0C12251A; // engine_word_0c362308_get()
    constexpr int16_t kSubstate11 = 11, kSubstate2 = 2;

    GuestFrame frame(16);    // saved r12, r13, fr15 and pr
    const int32_t value = load<int32_t>(panel + kPanelValue);
    if (!(value > kSlideLast) && value >= kSlideFirst) {
        // Tests the original makes whose outcomes all continue at the same
        // instruction, and a call of the y-origin getter whose result it
        // ignores; both kept as written.
        if (load<int16_t>(match_state(context) + kStateSubstate) != kSubstate11 &&
            load<int16_t>(match_state(context) + kStateSubstate) == kSubstate2) {
            static_cast<void>(load<int32_t>(panel + kPanelValue) > 0);
        }
        static_cast<void>(call_game<uint32_t>(kScreenOriginYGetter));
        float offset;
        if (load<int32_t>(panel + kPanelValue) > kSlideUpAbove) {
            offset = load<float>(panel + kOffset) - kSlideStep;
        } else {
            offset = load<float>(panel + kOffset) + kSlideStep;
        }
        store<float>(panel + kOffset, offset);
        if (load<float>(panel + kOffset) > 0.0f) store<float>(panel + kOffset, 0.0f);
    }
    call_game(kSetSlotPosition, kLayerA, 0u, op_ftrc(load<float>(panel + kOffset)));
    call_game(kSetSlotPosition, kLayerB, 0u, op_ftrc(load<float>(panel + kOffset)));
    if (load<int32_t>(panel + kPanelValue) < kSlideUpAbove) call_game(kDrawBarLayout, context, panel);

    const int32_t remaining = load<int32_t>(panel + kPanelValue) - 1;
    store<int32_t>(panel + kPanelValue, remaining);
    if (remaining > 0) return;
    store<int32_t>(panel + kPanelValue, 0);
    store<float>(panel + kOffset, 0.0f);
    store<float>(panel + kOffset24, 0.0f);
    call_game(kRedrawSlots, panel);
    call_game(kDrawBarLayout, context, panel);
    {
        GuestFrame stackArgument(4);
        store<uint32_t>(stackArgument[0], 1u);
        call_game(kNoop, 0u, 41u, 63u, 45u);
    }
    call_game(kClearLayerFlags, kLayerA);
    call_game(kSetSlotPosition, kLayerA, 0u, 0u);
    call_game(kSetSlotPosition, kLayerB, 0u, 0u);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09B1DC, hud_draw_side_status, game::hud::draw_side_status)
VS2_GAME_FUNCTION(0x0C09B67C, hud_draw_side_slot, game::hud::draw_side_slot)
VS2_GAME_FUNCTION(0x0C09B8F2, hud_draw_slot_cell_sprites, game::hud::draw_slot_cell_sprites)
VS2_GAME_FUNCTION(0x0C09BFD4, hud_slide_panel_slots, game::hud::slide_panel_slots)
