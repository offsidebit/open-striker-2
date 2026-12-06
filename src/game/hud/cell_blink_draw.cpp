// hud_cell_blink_draw: the "plain" cell drawer of a side panel (hud_draw_side_slot picks it when the side's slot
// state is 37 or its slot word +0x14 is 1; the paired drawer is hud_draw_slot_cell_sprites in side_drawers.cpp).
// Draws the side's three bar cells, each a player frame on `layer` and a state marker on `layer + 1` above it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {

// hud_cell_blink_draw (0C09BD68), on the match controller (context) with the HUD panel record, the side (a byte)
// and the sprite layer (a byte). Cell j (0..2) is drawn at x = side x (0C192E78) + column x (0C192E80) and
// y = screen origin word + 55 (a byte). The team's selected cell (s8 +181) shows, when it is also the team's
// marked cell (s8 +180), its player (team byte +328 + j) with frame variant 0 and the slot-state marker; when only
// the marked cell, the default player 13 with variant 2 and the blank marker; any other cell the default player
// 13 with variant 1 and the blank marker, except that the selected cell (not marked) blinks between variant 0 with
// the slot-state marker (hud_cell_blink_on) and variant 1 with the blank marker. Every placed sprite gets bit 15
// of its flags (bit 14 cleared) unless the layer is 0.
//
// The original also works out three values it never uses (kept below as such): a test of the match sub-state
// (whose T bit nothing reads), three marker bytes from the team record into a local array, and the phases of the
// side's three panel sprite records (hud_cell_blink_phase, a call without side effects).
void cell_blink_draw(ContextPointer context, uint32_t panel, uint32_t sideArgument, uint32_t layerArgument) {
    constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;  // sprite_layer_alloc(layer, x, y, frame) -> sprite
    constexpr uint32_t kCellBlinkPhase = 0x0C09BFB2;    // hud_cell_blink_phase(state)
    constexpr uint32_t kGetSlotState = 0x0C0AC750;      // match_get_slot_state(side)
    constexpr uint32_t kCellBlinkOn = 0x0C09C1F0;       // hud_cell_blink_on(): 1 or 0
    constexpr uint32_t kFrameBytes = 72;                // r8..r13, pr and 44 bytes of locals

    // Match controller and match state.
    constexpr uint32_t kTeams = 0x4C;           // team record pointers, one per side
    constexpr uint32_t kMatchState = 0x34;      // match state record
    constexpr uint32_t kStateSubstate = 0x10;   // s16

    // Team record.
    constexpr uint32_t kTeamMarkedCell = 180;   // s8
    constexpr uint32_t kTeamSelectedCell = 181; // s8
    constexpr uint32_t kTeamWord188 = 188;      // word
    constexpr uint32_t kTeamCellPlayers = 328;  // s8 per cell: player index

    // Panel record.
    constexpr uint32_t kPanelValue = 0x04;      // word
    constexpr uint32_t kPanelSideWord48 = 0x30; // word per side
    constexpr uint32_t kPanelSprites = 0x48;    // three 0x20-byte sprite records per side
    constexpr uint32_t kSideSpritesStride = 96, kSpriteRecordBytes = 32, kSpriteState = 16;

    // Frame tables.
    constexpr uint32_t kPlayerRows = 0x0C134758;   // s8 per player index: row of the player frame table
    constexpr uint32_t kPlayerFrames = 0x0C1347CE; // rows of three s16 frames (variants 0, 1, 2)
    constexpr uint32_t kPlayerRowBytes = 6;
    constexpr uint32_t kMarkerFrames = 0x0C192EA0; // s16 per slot state
    constexpr uint32_t kBlankMarker = kMarkerFrames + 2 * 9;   // the state 9 entry
    constexpr int32_t kDefaultPlayer = 13;

    // Layout.
    constexpr uint32_t kScreenOriginY = 0x0C362308;   // read through gd_status_second_word_get in the original
    constexpr uint32_t kCellsY = 54;
    constexpr uint32_t kSideCellX = 0x0C192E78;       // word per side
    constexpr uint32_t kColumnOffsets = 0x0C192E80;   // word per cell

    constexpr uint32_t kCells = 3;
    constexpr uint32_t kSpriteFlags = 0x34, kSpriteKeepMask = 0xFFFF3FFF, kSpriteFlag = 0x8000;

    GuestFrame frame(kFrameBytes);
    const uint32_t side = sideArgument & 0xFF;
    const uint32_t layer = layerArgument & 0xFF;
    const uint32_t team = load<uint32_t>(context.address + kTeams + 4 * side);
    const auto substate = [&] { return load<int16_t>(load<uint32_t>(context.address + kMatchState) + kStateSubstate); };

    // Unused: the original evaluates this and drops the result (the T bit it leaves is overwritten before any read).
    [[maybe_unused]] const bool unusedSubstateTest =
        substate() == 11 || (load<int32_t>(panel + kPanelValue) > 0 && substate() == 2);

    // The y wraps to a byte both before and after the one is added.
    const uint32_t y = static_cast<uint8_t>(static_cast<uint8_t>(load<uint32_t>(kScreenOriginY) + kCellsY) + 1);

    // Unused: three marker bytes, 13 unless the team's word +188 or the side's panel word +48 is zero; then the
    // selected cell's byte (cell 0 or 2, any other value cell 1) takes the team's cell player byte.
    [[maybe_unused]] uint8_t unusedMarkers[kCells] = {kDefaultPlayer, kDefaultPlayer, kDefaultPlayer};
    if (load<uint32_t>(team + kTeamWord188) == 0 || load<uint32_t>(panel + kPanelSideWord48 + 4 * side) == 0) {
        const int8_t selected = load<int8_t>(team + kTeamSelectedCell);
        const uint32_t cell = selected == 0 ? 0 : selected == 2 ? 2 : 1;
        unusedMarkers[cell] = load<uint8_t>(team + kTeamCellPlayers + cell);
    }

    // Unused: the phases of the side's three panel sprite records.
    const uint32_t sprites = panel + kPanelSprites + kSideSpritesStride * side;
    for (uint32_t i = 0; i < kCells; ++i) {
        loop_back_edge(0x0C09BE2E);   // the original's loop test comes first, so every pass goes through it
        [[maybe_unused]] const uint32_t phase =
            call_game<uint32_t>(kCellBlinkPhase, load<uint32_t>(sprites + kSpriteRecordBytes * i + kSpriteState));
    }

    // The side goes in as a sign-extended byte; the state comes back as one.
    const uint32_t sideByte = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(side)));
    const int32_t slotState = static_cast<int8_t>(call_game<uint32_t>(kGetSlotState, sideByte));
    const uint32_t stateMarker = kMarkerFrames + 2 * static_cast<uint32_t>(slotState);
    const int32_t selected = load<int8_t>(team + kTeamSelectedCell);
    const auto marked = [&] { return static_cast<int32_t>(load<int8_t>(team + kTeamMarkedCell)); };

    const auto place = [&](uint32_t spriteLayer, uint32_t x, uint32_t frameAddress) {
        const uint32_t frameNumber = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frameAddress)));
        const uint32_t sprite = call_game<uint32_t>(kSpriteLayerAlloc, spriteLayer, x, y, frameNumber);
        if (layer != 0 && sprite != 0) {
            const uint32_t flags = load<uint32_t>(sprite + kSpriteFlags);
            store<uint32_t>(sprite + kSpriteFlags, (flags & kSpriteKeepMask) | kSpriteFlag);
        }
    };

    for (uint32_t cell = 0; cell < kCells; ++cell) {
        loop_back_edge(0x0C09BE88);   // as above
        const int32_t j = static_cast<int32_t>(cell);
        const uint32_t x = load<uint32_t>(kColumnOffsets + 4 * cell) + load<uint32_t>(kSideCellX + 4 * side);
        const int32_t player = marked() == j && selected == j
                                   ? load<int8_t>(team + kTeamCellPlayers + cell)
                                   : kDefaultPlayer;
        const uint8_t row = static_cast<uint8_t>(load<int8_t>(kPlayerRows + static_cast<uint32_t>(player)));
        uint32_t variant;
        if (marked() == j) {
            variant = selected == j ? 0 : 2;
        } else {
            variant = selected == j && call_game<int32_t>(kCellBlinkOn) != 0 ? 0 : 1;
        }
        place(layer, x, kPlayerFrames + kPlayerRowBytes * row + 2 * variant);

        uint32_t marker = kBlankMarker;
        if (selected == j && (marked() == j || call_game<int32_t>(kCellBlinkOn) != 0)) marker = stateMarker;
        place(layer + 1, x, marker);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09BD68, hud_cell_blink_draw, game::hud::cell_blink_draw)
