// Memory card screen drawing: the per-card block meter of the save/load screens.
//
// Sprites are placed on the screen's 8-pixel grid: cell (column, row) is at x = 8 * column (+ 4 for the centred
// sprites), y = 8 * row. Grid coordinates are unsigned words in the original, converted to float the way the
// compiler converts unsigned values (signed conversion, plus 2^32 when the word is negative).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kGetLayerScale = 0x0C122638;     // sprite_layer_get_scale(layer) -> depth of a sprite layer
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr uint32_t kScreenFrameCounter = 0x0C349F38;   // word: frames since the memory card screen opened
constexpr uint32_t kDigitSprites = 0x0C17FC2E;         // halfword sprite ids of the digits 0..9

constexpr float kCell = 8.0f, kHalfCell = 4.0f;
constexpr float kOpaque = 1.0f, kUnitScale = 1.0f;
constexpr float kTwoTo32 = 0x1p32f;

// The unsigned word-to-float conversion the compiler emits: a signed conversion, corrected by 2^32 for words whose
// top bit is set.
float unsigned_to_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result += kTwoTo32;
    return result;
}

float layer_depth(float factor) { return call_game<float>(kGetLayerScale, 0) * factor; }

}  // namespace

// vmu_draw_block_meter: one memory card's block meter. `blocks` (a byte, 0..200) is shown as a bar scaled by the share of
// the 200 blocks it does not cover and as a three-digit number; when it is below `needed` (unless `needed` is -99,
// "no requirement") the bar is drawn full width instead, pulsing with the screen's frame counter (alpha 0.0 .. 1.0 in
// steps of 0.1, period 11 frames). Layout, from the cell (column, row): frame sprite at (column, row), bar one cell
// down and right, then on row + 2 a label at the left, the number in columns + 7 .. + 9 (leading zeros blank) and
// a trailing sprite at column + 10.
void draw_block_meter(uint32_t blocks, uint32_t column, uint32_t row, int16_t needed) {
    constexpr int32_t kTotalBlocks = 200;
    constexpr float kTotalBlocksF = 200.0f, kBarCells = 12.5f;
    constexpr float kFrameDepth = 0.7f;  // 0x3F333333, the nearest float to 0.7
    constexpr float kInnerDepth = 0.5f;
    constexpr float kPulseStep = 0x1.999998p-4f;  // 0x3DCCCCCC, one ulp below 0.1f
    constexpr uint32_t kPulsePeriod = 11;
    constexpr int16_t kNoRequirement = -99;
    constexpr int32_t kSpriteFrame = 20612, kSpriteBar = 17865, kSpriteLabel = 20610, kSpriteTail = 20613;
    constexpr uint32_t kNumberColumn = 7, kTailColumn = 10;
    // The frame is 48 bytes of saved registers, pr and MACL plus 32 bytes of locals.
    constexpr uint32_t kFrameBytes = 80;

    const SavedMacl saved_macl;  // pushed on entry, popped on exit
    const GuestFrame frame(kFrameBytes);

    const uint32_t count = blocks & 0xFF;
    const int8_t countSigned = static_cast<int8_t>(blocks);  // the byte local reloaded sign-extended
    const float barWidth = static_cast<float>(kTotalBlocks - static_cast<int32_t>(count)) / kTotalBlocksF * kBarCells;

    // Frame of the meter.
    const float frameDepth = layer_depth(kFrameDepth);
    const float frameY = unsigned_to_float(row) * kCell;
    const float frameX = kCell * unsigned_to_float(column) + kHalfCell;
    call_game(kDrawSpriteAlpha, kSpriteFrame, frameX, frameY, kUnitScale, kUnitScale, frameDepth, kOpaque);

    // The bar.
    const float barY = unsigned_to_float(row + 1) * kCell;
    const float barX = kCell * unsigned_to_float(column + 1) + kHalfCell;
    if (static_cast<int32_t>(count - static_cast<uint32_t>(static_cast<int32_t>(needed))) >= 0 ||
        needed == kNoRequirement) {
        const float depth = layer_depth(kInnerDepth);
        call_game(kDrawSpriteAlpha, kSpriteBar, barX, barY, barWidth, kUnitScale, depth, kOpaque);
    } else {
        const uint32_t phase = game_umod(load<uint32_t>(kScreenFrameCounter), kPulsePeriod);
        const float alpha = unsigned_to_float(phase) * kPulseStep;
        float depth;
        {
            // The original keeps the alpha pushed on the stack across the depth lookup.
            const PushedWords spilled{0};
            store<float>(spilled[0], alpha);
            depth = layer_depth(kInnerDepth);
        }
        call_game(kDrawSpriteAlpha, kSpriteBar, barX, barY, kBarCells, kUnitScale, depth, alpha);
    }

    // Label and trailing sprite of the number row.
    const float labelDepth = layer_depth(kInnerDepth);
    const float numberY = unsigned_to_float(row + 2) * kCell;
    call_game(kDrawSpriteAlpha, kSpriteLabel, frameX, numberY, kUnitScale, kUnitScale, labelDepth, kOpaque);
    const float tailDepth = layer_depth(kInnerDepth);
    const float tailX = kCell * unsigned_to_float(column + kTailColumn) + kCell;
    call_game(kDrawSpriteAlpha, kSpriteTail, tailX, numberY, kUnitScale, kUnitScale, tailDepth, kOpaque);

    // Decimal digits. The tens dividend subtracts 100 * (hundreds & 0xFF) and the ones digit 100 * (hundreds & 0xFFFF)
    // (two 16-bit multiplies of different operands), both from the byte reloaded with different extensions.
    constexpr int32_t kHundred = 100, kTen = 10;
    const int32_t hundreds = game_div(static_cast<int32_t>(count), kHundred);
    const uint32_t tensDividend = count - multiply_u16(static_cast<uint32_t>(hundreds) & 0xFF, kHundred);
    const int32_t tens = game_div(static_cast<int32_t>(tensDividend), kTen);
    const uint32_t hundredsPart = multiply_u16(static_cast<uint32_t>(hundreds), kHundred);
    const uint8_t ones = static_cast<uint8_t>(static_cast<uint32_t>(static_cast<int32_t>(countSigned)) - hundredsPart -
                                              static_cast<uint32_t>(tens) * kTen);

    const auto digit_sprite = [](uint32_t digit) {
        return static_cast<int32_t>(load<int16_t>(kDigitSprites + 2 * digit));
    };
    const auto draw_digit = [&](uint32_t digit, uint32_t offset) {
        const float depth = layer_depth(kInnerDepth);
        const float x = kCell * unsigned_to_float(column + kNumberColumn + offset) + kHalfCell;
        call_game(kDrawSpriteAlpha, digit_sprite(digit), x, numberY, kUnitScale, kUnitScale, depth, kOpaque);
    };
    const uint32_t hundredsDigit = static_cast<uint32_t>(hundreds) & 0xFF;
    const uint32_t tensDigit = static_cast<uint32_t>(tens) & 0xFF;
    if (hundredsDigit != 0) draw_digit(hundredsDigit, 0);
    if (hundredsDigit != 0 || tensDigit != 0) draw_digit(tensDigit, 1);
    draw_digit(ones, 2);
}

namespace {

constexpr uint32_t kSetPair = 0x0C027E40;  // gfx_set_pair(first, second)
constexpr uint32_t kPortGet = 0x0C1233B4;  // pad_port_get(port) -> port state record
constexpr uint32_t kBuildPresentMask = 0x0C11C48E;  // vmu_build_present_mask(byte *mask)
constexpr uint32_t kDrawBlockMeter = 0x0C11AB6C;  // vmu_draw_block_meter(blocks, column, row, needed)
constexpr uint32_t kPlaySe = 0x0C11603E;  // snd_play_se_command_2(sound)

constexpr uint32_t kSelectedSlot = 0x0C349F20;  // signed byte: slot under the cursor (port * 2 + unit), >= 8 none
constexpr uint32_t kScreenPhase = 0x0C349F24;  // byte: 9 hides the cursor and ignores input
constexpr uint32_t kSlotBlocks = 0x0C349F0E;  // signed byte per slot: block count shown by its meter
constexpr uint32_t kPortLabels = 0x0C17FBFA;  // halfword sprite ids of the port letters, one per port
constexpr uint32_t kUnitLabels = 0x0C17FC02;  // halfword sprite ids of the unit numbers, one per unit of a port

// Signed byte variables of the screen; each access is a byte load or store, as in the original.
int32_t selected_slot() { return load<int8_t>(kSelectedSlot); }
void set_selected_slot(int32_t slot) { store<uint8_t>(kSelectedSlot, static_cast<uint8_t>(slot)); }

// shad of the constant 1 by `count`: a left shift by count mod 32, or 0 for a negative count (an arithmetic right
// shift of 1), reduced to the low byte the original tests.
uint32_t slot_bit(int32_t count) { return count >= 0 ? (1u << (count & 31)) & 0xFF : 0; }

}  // namespace

// vmu_slot_select_update: draws the memory card slot selection screen and moves its cursor. `mode` 4 and 3 add a title sprite
// (3 also takes the controlling side from the goal record and the context's team); every mode draws one box per
// controller port with its letter and a device status icon, then, for the slots whose card answers (the mask built
// by vmu_build_present_mask), the slot entry, a marker for slots flagged in a per-screen byte (not in mode 3) and the
// block meter (not in mode 4), and finally the pulsing cursor and the footer. The directional buttons of the
// controlling side(s) (context word +68: side A in bits 4..7, side B in bits 20..23) move the cursor between the
// present slots, playing sound 292 when it moves.
void draw_slot_select(uint32_t mode, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 104;  // 48 bytes of saved registers, pr and MACL plus 56 bytes of locals
    constexpr uint32_t kMaskLocal = 0;  // byte: present-slot mask, written by vmu_build_present_mask
    constexpr int32_t kPairArgument = 16;
    constexpr int32_t kModeLoad = 4, kModeGoal = 3;
    constexpr uint8_t kBothSides = 2;  // the side byte for the non-goal modes (+1 gives both bits)
    constexpr uint32_t kGoalRecord = 0x0C29E1A0, kGoalSideField = 10, kGoalSideBits = 0x0402;  // 2 bits at bit 4
    constexpr uint32_t kCtxTeam = 52, kTeamSide = 84, kCtxButtons = 68;
    constexpr uint32_t kMarkedSlotsLoad = 0x0C349F26, kMarkedSlotsOther = 0x0C349E30;  // byte: slot bit mask

    constexpr float kTitleDepth = 0x1.999998p-1f;  // 0x3F4CCCCC, one ulp below 0.8f; also the box depth
    constexpr float kLabelDepth = 0.7f;  // 0x3F333333
    constexpr float kCell = 8.0f;

    const SavedMacl saved_macl;  // pushed on entry, popped on exit
    const GuestFrame frame(kFrameBytes);
    const uint32_t mask = frame[kMaskLocal];
    store<uint8_t>(mask, 0);

    const int32_t screenMode = static_cast<int32_t>(mode & 0xFF);
    uint8_t sides;
    uint8_t markedSlots = 0;
    call_game(kSetPair, kPairArgument, kPairArgument);
    if (screenMode == kModeLoad) {
        sides = kBothSides;
        const float depth = layer_depth(kTitleDepth);
        call_game(kDrawSpriteAlpha, 20519, 256.0f, 24.0f, kUnitScale, kUnitScale, depth, kOpaque);
        markedSlots = static_cast<uint8_t>(load<int8_t>(kMarkedSlotsLoad));
    } else if (screenMode == kModeGoal) {
        const uint32_t goalSide = bitfield_extract_s16(kGoalRecord + kGoalSideField, kGoalSideBits);
        const uint32_t team = load<uint32_t>(context.address + kCtxTeam);
        const int32_t teamSide = load<int8_t>(team + kTeamSide);
        sides = static_cast<uint8_t>(goalSide ^ static_cast<uint32_t>(teamSide));
        const float depth = layer_depth(kTitleDepth);
        call_game(kDrawSpriteAlpha, 20528, 136.0f, 32.0f, kUnitScale, kUnitScale, depth, kOpaque);
    } else {
        sides = kBothSides;
        markedSlots = static_cast<uint8_t>(load<int8_t>(kMarkedSlotsOther));
    }

    // One box per controller port: an upper box (rows 80..176) and a lower one (192..408), three columns wide (left
    // edge, a middle 13 cells wide, right edge), each with a translucent fill.
    struct BoxPiece {
        int32_t sprite;
        uint8_t column;  // 0 left edge, 1 middle, 2 right edge
        float y, scaleX, scaleY;
    };
    static constexpr BoxPiece kBoxPieces[] = {
        {20557, 0, 80.0f, 1.0f, 1.0f},   {20562, 1, 80.0f, 13.0f, 1.0f}, {20559, 2, 80.0f, 1.0f, 1.0f},
        {20560, 0, 88.0f, 1.0f, 12.0f},  {20561, 2, 88.0f, 1.0f, 12.0f}, {20556, 0, 176.0f, 1.0f, 1.0f},
        {20555, 1, 176.0f, 13.0f, 1.0f}, {20558, 2, 176.0f, 1.0f, 1.0f}, {20557, 0, 192.0f, 1.0f, 1.0f},
        {20562, 1, 192.0f, 13.0f, 1.0f}, {20559, 2, 192.0f, 1.0f, 1.0f}, {20560, 0, 200.0f, 1.0f, 26.0f},
        {20561, 2, 200.0f, 1.0f, 26.0f}, {20556, 0, 408.0f, 1.0f, 1.0f}, {20555, 1, 408.0f, 13.0f, 1.0f},
        {20558, 2, 408.0f, 1.0f, 1.0f},
    };
    constexpr int32_t kPorts = 4, kPortColumns = 17;
    constexpr int32_t kBoxColumns[3] = {7, 8, 21};
    constexpr int32_t kSpriteFill = 17859;
    constexpr float kFillAlpha = 0x1.333332p-1f;  // 0x3F199999, one ulp below 0.6f
    constexpr float kUpperFillDepth = 0.9f, kLowerFillDepth = 0x1.b33332p-1f;  // 0x3F666666, 0x3F599999
    constexpr uint32_t kDeviceWord = 0x000F06FE, kDeviceBusy = 0x2, kNoDevice = 2047;
    for (int32_t port = 0; port < kPorts; ++port) {
        const int32_t base = port * kPortColumns;
        float columnX[3];
        for (int32_t i = 0; i < 3; ++i) columnX[i] = static_cast<float>(base + kBoxColumns[i]) * kCell;
        for (const BoxPiece& piece : kBoxPieces) {
            const float depth = layer_depth(kTitleDepth);
            call_game(kDrawSpriteAlpha, piece.sprite, columnX[piece.column], piece.y, piece.scaleX, piece.scaleY, depth,
                      kOpaque);
        }
        const float upperFillDepth = layer_depth(kUpperFillDepth);
        call_game(kDrawSpriteAlpha, kSpriteFill, columnX[0], 80.0f, 15.0f, 13.0f, upperFillDepth, kFillAlpha);
        const float lowerFillDepth = layer_depth(kLowerFillDepth);
        call_game(kDrawSpriteAlpha, kSpriteFill, columnX[0], 192.0f, 15.0f, 27.0f, lowerFillDepth, kFillAlpha);

        // Port caption and letter.
        const float captionDepth = layer_depth(kLabelDepth);
        call_game(kDrawSpriteAlpha, 20554, static_cast<float>(base + 10) * kCell, 128.0f, kUnitScale, kUnitScale,
                  captionDepth, kOpaque);
        const float letterDepth = layer_depth(kLabelDepth);
        const int32_t letter = load<int16_t>(kPortLabels + 2 * static_cast<uint32_t>(port));
        call_game(kDrawSpriteAlpha, letter, static_cast<float>(base + 17) * kCell, 128.0f, kUnitScale, kUnitScale,
                  letterDepth, kOpaque);

        // Device status icon: the expected device and not busy, or no device at all.
        uint32_t state;
        {
            const PushedWords spilled{frame[40 + 4 * static_cast<uint32_t>(port)]};  // the original's local slot
            state = call_game<uint32_t>(kPortGet, port);
        }
        const float iconX = static_cast<float>(base + 8) * kCell;
        if (load<uint32_t>(state) == kDeviceWord && (load<uint32_t>(state + 4) & kDeviceBusy) == 0) {
            const float depth = layer_depth(kTitleDepth);
            call_game(kDrawSpriteAlpha, 20488, iconX, 88.0f, kUnitScale, kUnitScale, depth, kOpaque);
        } else if (load<uint32_t>(state) == kNoDevice) {
            const float depth = layer_depth(kTitleDepth);
            call_game(kDrawSpriteAlpha, 20489, iconX, 88.0f, kUnitScale, kUnitScale, depth, kOpaque);
        }
    }

    // The eight slots, two units per port: unit 0 at row 30, unit 1 at row 44 of the port's column.
    call_game(kBuildPresentMask, mask);
    constexpr int32_t kSlots = 8, kUnitsPerPort = 2, kUnitRows = 14;
    constexpr float kSelectedDepth = 0.9f;
    for (int32_t slot = 0; slot < kSlots; ++slot) {
        const float entryDepth = layer_depth(kLabelDepth);
        const int32_t unit = slot % kUnitsPerPort;
        const int32_t unitRow = static_cast<int32_t>(multiply_32(static_cast<uint32_t>(unit), kUnitRows));
        const int32_t base = (slot / kUnitsPerPort) * kPortColumns;
        const float entryY = static_cast<float>(unitRow + 30) * kCell;
        call_game(kDrawSpriteAlpha, 20566, static_cast<float>(base + 10) * kCell, entryY, kUnitScale, kUnitScale,
                  entryDepth, kOpaque);
        const float numberDepth = layer_depth(kLabelDepth);
        const int32_t number = load<int16_t>(kUnitLabels + 2 * static_cast<uint32_t>(unit));
        call_game(kDrawSpriteAlpha, number, static_cast<float>(base + 17) * kCell, entryY, kUnitScale, kUnitScale,
                  numberDepth, kOpaque);
        if ((load<uint8_t>(mask) & slot_bit(slot)) == 0) continue;

        const float slotDepth = layer_depth(kSelectedDepth);
        const int32_t slotRow = static_cast<int32_t>(multiply_32(static_cast<uint32_t>(unit), kUnitRows));
        call_game(kDrawSpriteAlpha, 20490, static_cast<float>(base + 10) * kCell,
                  static_cast<float>(slotRow + 25) * kCell, kUnitScale, kUnitScale, slotDepth, kOpaque);
        if (screenMode != kModeGoal && (markedSlots & slot_bit(slot)) == 0) {
            const float markDepth = layer_depth(kLabelDepth);
            const int32_t markRow = static_cast<int32_t>(multiply_32(static_cast<uint32_t>(unit), kUnitRows));
            call_game(kDrawSpriteAlpha, 20505, static_cast<float>(base + 10) * kCell,
                      static_cast<float>(markRow + 26) * kCell, kUnitScale, kUnitScale, markDepth, kOpaque);
        }
        if (screenMode != kModeLoad) {
            const int32_t meterRow = static_cast<int32_t>(multiply_32(static_cast<uint32_t>(unit), kUnitRows));
            const int32_t blocks = load<int8_t>(kSlotBlocks + static_cast<uint32_t>(slot));
            constexpr int32_t kNoRequirement = -99;
            call_game(kDrawBlockMeter, blocks, base + 7, meterRow + 35, kNoRequirement);
        }
    }

    // The cursor's opacity follows a triangle wave over 50 frames (0..25..1), offset by 2: alpha 0.08 .. 1.08.
    constexpr uint32_t kPulsePeriod = 50;
    constexpr float kPulsePeak = 25.0f, kPulseMirror = 49.0f, kPulseOffset = 2.0f, kPulseStep = 0.04f;
    constexpr uint8_t kPhaseNoCursor = 9;
    const uint32_t phase = game_umod(load<uint32_t>(kScreenFrameCounter), kPulsePeriod);
    // Unsigned conversion in its compare-with-zero form (the fixup never fires for a remainder below 50).
    float pulse = static_cast<float>(static_cast<int32_t>(phase));
    if (0.0f > pulse) pulse += kTwoTo32;
    if (!(kPulsePeak > pulse)) pulse = std::fabs(kPulseMirror - pulse);
    if (selected_slot() < kSlots && load<uint8_t>(kScreenPhase) != kPhaseNoCursor) {
        pulse += kPulseOffset;
        const float alpha = pulse * kPulseStep;
        float depth;
        int32_t slot;
        {
            // The original keeps the alpha pushed on the stack across the depth lookup.
            const PushedWords spilled{0};
            store<float>(spilled[0], alpha);
            depth = layer_depth(kTitleDepth);
            slot = selected_slot();
        }
        const int32_t row = static_cast<int32_t>(multiply_32(static_cast<uint32_t>(slot % kUnitsPerPort), kUnitRows));
        const int32_t base = (slot / kUnitsPerPort) * kPortColumns;
        call_game(kDrawSpriteAlpha, 20490, static_cast<float>(base + 10) * kCell, static_cast<float>(row + 25) * kCell,
                  kUnitScale, kUnitScale, depth, alpha);
    }

    // Footer.
    constexpr float kFooterY = 424.0f;
    constexpr struct {
        int32_t sprite;
        float x;
    } kFooter[] = {{20522, 432.0f}, {20523, 496.0f}, {20609, 456.0f}, {20569, 520.0f}};
    for (const auto& piece : kFooter) {
        const float depth = layer_depth(kTitleDepth);
        call_game(kDrawSpriteAlpha, piece.sprite, piece.x, kFooterY, kUnitScale, kUnitScale, depth, kOpaque);
    }

    const auto present = [&](int32_t slot) { return (load<uint8_t>(mask) & slot_bit(slot)) != 0; };
    // A step that lands on an empty slot tries the other unit of the same port, then (if that is empty too) moves
    // back to the first unit before the next step.
    const auto try_other_unit = [&]() {
        if (present(selected_slot())) return;
        set_selected_slot(selected_slot() ^ 1);
        if (present(selected_slot())) return;
        set_selected_slot(selected_slot() ^ 1);
    };
    // Repeats `step` until the cursor is on a present slot; after five steps it gives up and parks the cursor
    // 8 slots further (off the list).
    const auto step_ports = [&](auto step) {
        int32_t steps = 0;
        do {
            step();
            try_other_unit();
            if (++steps > 4) {
                set_selected_slot(selected_slot() + kSlots);
                return;
            }
        } while (!present(selected_slot()));
    };
    // The sound compares the new (sign-extended) cursor with the old one zero-extended, as the original does.
    constexpr int32_t kMoveSound = 292;
    const auto sound_if_moved = [&](int8_t before) {
        if (selected_slot() != static_cast<int32_t>(static_cast<uint8_t>(before))) call_game(kPlaySe, kMoveSound);
    };

    if (load<uint8_t>(kScreenPhase) != kPhaseNoCursor) {
        // Each direction tests one button bit of side A (low half) and/or side B (high half).
        const uint32_t sideBits = static_cast<uint32_t>(sides) + 1;
        const auto pressed = [&](uint32_t sideABit, uint32_t sideBBit) {
            const uint32_t buttons = ((sideBits & 1) << sideABit) | ((sideBits & 2) << (sideBBit - 1));
            return (load<uint32_t>(context.address + kCtxButtons) & buttons) != 0;
        };
        if (pressed(7, 23)) {  // next port
            const int8_t before = static_cast<int8_t>(selected_slot());
            if (selected_slot() < kSlots) {
                step_ports([&] {
                    set_selected_slot(selected_slot() + 2);
                    set_selected_slot(selected_slot() % kSlots);
                });
            }
            sound_if_moved(before);
        }
        if (pressed(6, 22)) {  // previous port
            const int8_t before = static_cast<int8_t>(selected_slot());
            if (selected_slot() < kSlots) {
                step_ports([&] {
                    const int32_t slot = selected_slot();
                    if (slot >= 2) {
                        set_selected_slot(selected_slot() - 2);
                    } else {
                        set_selected_slot(slot + 6);
                    }
                });
            }
            sound_if_moved(before);
        }
        if (pressed(5, 21)) {  // second unit of the port
            const int8_t before = static_cast<int8_t>(selected_slot());
            if (selected_slot() < kSlots) {
                const int32_t slot = selected_slot();
                if ((slot & 1) == 0 && (load<uint8_t>(mask) & slot_bit(slot + 1)) != 0) {
                    set_selected_slot(selected_slot() + 1);
                }
            }
            sound_if_moved(before);
        }
        if (pressed(4, 20)) {  // first unit of the port
            const int8_t before = static_cast<int8_t>(selected_slot());
            if (selected_slot() < kSlots) {
                const int32_t slot = selected_slot();
                if ((slot & 1) != 0 && (load<uint8_t>(mask) & slot_bit(slot - 1)) != 0) {
                    set_selected_slot(selected_slot() - 1);
                }
            }
            sound_if_moved(before);
        }
    }

    // Keep the cursor on a present slot: an unset cursor takes the first present one; a cursor on an empty slot
    // tries the other unit, then walks forward (wrapping) for up to eight more slots before parking off the list.
    if (selected_slot() >= kSlots) {
        for (int32_t slot = 0; slot < kSlots; ++slot) {
            if (present(slot)) {
                set_selected_slot(slot);
                break;
            }
        }
    }
    const int32_t slot = selected_slot();
    if (slot >= kSlots || (load<uint8_t>(mask) & slot_bit(slot)) != 0) return;
    int32_t steps = 0;
    do {
        if (steps++ == 0) {
            set_selected_slot(selected_slot() ^ 1);
        } else {
            set_selected_slot(selected_slot() + 1);
            set_selected_slot(selected_slot() % kSlots);
            if (steps > kSlots) {
                set_selected_slot(selected_slot() + kSlots);
                return;
            }
        }
    } while (!present(selected_slot()));
}

namespace {

constexpr uint32_t kPanelFinish = 0x0C11B152;  // sub_0c11b152(3): called after the panels of messages 1 and 20

constexpr uint32_t kPanelMessage = 0x0C349E32;  // byte: message last shown by the panel
constexpr uint32_t kPanelState = 0x0C349F19;  // signed byte: 0 idle, 1..3 answered, 5 closing
constexpr uint32_t kPanelTimer = 0x0C349F1A;  // signed byte: fade timer (alpha = timer / 10 while not idle)
constexpr uint32_t kPanelSide = 0x0C349F2A;  // signed byte: which of the two layout records to use
constexpr uint32_t kPanelValue = 0x0C349F3C;  // word: two-digit value shown by message 20
constexpr uint32_t kLayouts = 0x0C17FC9A;  // 44-byte layout records: (column, row) byte pairs
constexpr uint32_t kLayoutBytes = 44;
constexpr uint32_t kPanelDigits = 0x0C17FC7E;  // halfword sprite ids of the digits 0..9
constexpr uint32_t kPortLetters = 0x0C17FC92;  // halfword sprite ids of the port letters A..D

}  // namespace

// vmu_draw_panel: the memory card message panel. Steps the panel's state (an answered state 1..3 becomes the result
// once the timer has run down to 1, the result is 4 while it runs; the closing state 5 counts the timer up and
// returns to idle at 9), draws the panel frame and, for messages 1..21, the message's title sprite and the values
// it shows (the slot's port letter and unit digit, digits 1 and 2, or the two digits of the word at 0C349F3C)
// faded by the timer. `slot` is port * 2 + unit. Returns 0, 4 or the answered state.
int32_t draw_message_panel(uint32_t message, uint32_t slot) {
    // 48 bytes of saved registers, pr and MACL plus 76 bytes of locals.
    constexpr uint32_t kFrameBytes = 124;
    constexpr uint8_t kStateIdle = 0, kStateClosing = 5, kTimerDone = 1, kTimerClosed = 9;
    constexpr int32_t kResultBusy = 4;
    constexpr float kTimerSteps = 10.0f;

    const SavedMacl saved_macl;  // pushed on entry, popped on exit
    const GuestFrame frame(kFrameBytes);

    const int8_t side = load<int8_t>(kPanelSide);
    const int32_t slotIndex = static_cast<int32_t>(slot & 0xFF);
    const uint8_t port = static_cast<uint8_t>(slotIndex >> 1);
    const uint8_t unitDigit = static_cast<uint8_t>(slotIndex % 2 + 1);
    int32_t result = 0;
    store<uint8_t>(kPanelMessage, static_cast<uint8_t>(message));

    const int8_t state = load<int8_t>(kPanelState);
    const uint8_t timer = static_cast<uint8_t>(load<int8_t>(kPanelTimer));
    const uint8_t stateByte = static_cast<uint8_t>(state);
    if (stateByte == 1 || stateByte == 2 || stateByte == 3) {
        result = kResultBusy;
        if (timer == kTimerDone) {
            result = stateByte;
            store<uint8_t>(kPanelState, kStateClosing);
        }
        store<uint8_t>(kPanelTimer, static_cast<uint8_t>(load<int8_t>(kPanelTimer) - 1));
    } else if (stateByte == kStateClosing) {
        if (timer == kTimerClosed) store<uint8_t>(kPanelState, kStateIdle);
        store<uint8_t>(kPanelTimer, static_cast<uint8_t>(load<int8_t>(kPanelTimer) + 1));
    }

    // The panel: two translucent backgrounds and a lighter inner one, then the border (corners, edges).
    struct PanelPiece {
        int32_t sprite;
        float x, y, scaleX, scaleY, depthFactor, alpha;
    };
    constexpr float kShade = 0x1.333332p-1f;  // 0x3F199999, one ulp below 0.6f
    constexpr float kBorderDepth = 0.44f;  // 0x3EE147AE
    static constexpr PanelPiece kPanel[] = {
        {17858, 62.0f, 160.0f, 64.5f, 21.0f, 0.45f, kShade},  // 0x3EE66666
        {17857, 62.0f, 160.0f, 64.5f, 21.0f, 0x1.d70a3cp-2f, 1.0f},  // 0x3EEB851E, one ulp below 0.46f
        {17857, 84.0f, 176.0f, 64.0f, 22.0f, 0.47f, kShade},  // 0x3EF0A3D7
        {20615, 56.0f, 152.0f, 1.0f, 1.0f, kBorderDepth, 1.0f},
        {20619, 64.0f, 152.0f, 63.0f, 1.0f, kBorderDepth, 1.0f},
        {20617, 568.0f, 152.0f, 1.0f, 1.0f, kBorderDepth, 1.0f},
        {20618, 56.0f, 168.0f, 1.0f, 19.0f, kBorderDepth, 1.0f},
        {20618, 568.0f, 168.0f, 1.0f, 19.0f, kBorderDepth, 1.0f},
        {20614, 56.0f, 320.0f, 1.0f, 1.0f, kBorderDepth, 1.0f},
        {20619, 64.0f, 320.0f, 64.0f, 1.0f, kBorderDepth, 1.0f},
        {20616, 568.0f, 320.0f, 1.0f, 1.0f, kBorderDepth, 1.0f},
    };
    for (const PanelPiece& piece : kPanel) {
        const float depth = layer_depth(piece.depthFactor);
        call_game(kDrawSpriteAlpha, piece.sprite, piece.x, piece.y, piece.scaleX, piece.scaleY, depth, piece.alpha);
    }

    const float alpha = load<int8_t>(kPanelState) == 0
                            ? kOpaque
                            : static_cast<float>(static_cast<int32_t>(load<uint8_t>(kPanelTimer))) / kTimerSteps;
    constexpr float kTextDepth = 0x1.999998p-2f;  // 0x3ECCCCCC, one ulp below 0.4f
    constexpr float kTitleX = 80.0f;
    constexpr float kLift = -1.0f;  // values sit one pixel above their grid row
    constexpr int32_t kValueColumn = 10;
    const uint32_t layout = kLayouts + multiply_u16(kLayoutBytes, static_cast<uint32_t>(static_cast<uint8_t>(side)));
    const uint32_t portLetter = kPortLetters + 2 * static_cast<uint32_t>(port);
    const uint32_t unitSprite = kPanelDigits + 2 * static_cast<uint32_t>(unitDigit);

    const auto draw_title = [&](int32_t sprite, float y) {
        const float depth = layer_depth(kTextDepth);
        call_game(kDrawSpriteAlpha, sprite, kTitleX, y, kUnitScale, kUnitScale, depth, alpha);
    };
    // A value sprite at the layout's (column, row) pair `pair`, rows counted from `firstRow`.
    const auto value_x = [&](uint32_t pair) {
        return static_cast<float>(static_cast<int32_t>(load<uint8_t>(layout + pair)) + kValueColumn) * kCell;
    };
    const auto value_y = [&](uint32_t pair, int32_t firstRow) {
        return kCell * static_cast<float>(static_cast<int32_t>(load<uint8_t>(layout + pair + 1)) + firstRow) + kLift;
    };
    const auto draw_value = [&](uint32_t pair, int32_t firstRow, uint32_t spriteAddress) {
        const float depth = layer_depth(kTextDepth);
        const int32_t sprite = load<int16_t>(spriteAddress);
        call_game(kDrawSpriteAlpha, sprite, value_x(pair), value_y(pair, firstRow), kUnitScale, kUnitScale, depth,
                  alpha);
    };
    // The port letter and unit digit of the slot, at two consecutive pairs.
    const auto draw_slot_name = [&](uint32_t pair, int32_t firstRow) {
        draw_value(pair, firstRow, portLetter);
        draw_value(pair + 2, firstRow, unitSprite);
    };
    constexpr int32_t kFinishArgument = 3;

    switch (message & 0xFF) {
        case 1:
            draw_title(17913, 168.0f);
            draw_value(12, 21, kPanelDigits + 2 * 1);
            draw_value(14, 21, kPanelDigits + 2 * 2);
            call_game(kPanelFinish, kFinishArgument);
            break;
        case 2:
            draw_title(17914, 208.0f);
            draw_value(16, 26, kPanelDigits + 2 * 1);
            draw_value(18, 26, kPanelDigits + 2 * 2);
            break;
        case 3: draw_title(17917, 208.0f); break;
        case 4:
            draw_title(17916, 176.0f);
            draw_slot_name(24, 22);
            draw_title(17918, 232.0f);
            draw_slot_name(28, 29);
            break;
        case 5:
            draw_title(17915, 176.0f);
            draw_slot_name(20, 22);
            draw_title(17918, 232.0f);
            draw_slot_name(28, 29);
            break;
        case 6:
            draw_title(17916, 192.0f);
            draw_slot_name(24, 24);
            break;
        case 7:
            draw_title(17915, 192.0f);
            draw_slot_name(20, 24);
            break;
        case 8: draw_title(17911, 200.0f); break;
        case 9: draw_title(17925, 192.0f); break;
        case 10: draw_title(17924, 192.0f); break;
        case 11: draw_title(17926, 192.0f); break;
        case 12:
            draw_title(17921, 192.0f);
            draw_slot_name(40, 24);
            break;
        case 13:
            draw_title(17920, 192.0f);
            draw_slot_name(36, 24);
            break;
        case 14: draw_title(17922, 208.0f); break;
        case 15: draw_title(17908, 208.0f); break;
        case 16: draw_title(17903, 208.0f); break;
        case 17: draw_title(17927, 208.0f); break;
        case 18: draw_title(17904, 192.0f); break;
        case 19: draw_title(17923, 192.0f); break;
        case 20: {
            // Tens and ones of the panel value; the original divides after each depth lookup.
            constexpr uint32_t kTen = 10;
            constexpr int32_t kValueRow = 23;
            draw_title(17905, 184.0f);
            const float tensDepth = layer_depth(kTextDepth);
            const uint32_t tens = game_udiv(load<uint32_t>(kPanelValue), kTen);
            call_game(kDrawSpriteAlpha, static_cast<int32_t>(load<int16_t>(kPanelDigits + 2 * tens)), value_x(0),
                      value_y(0, kValueRow), kUnitScale, kUnitScale, tensDepth, alpha);
            const float onesDepth = layer_depth(kTextDepth);
            const uint32_t ones = game_umod(load<uint32_t>(kPanelValue), kTen);
            call_game(kDrawSpriteAlpha, static_cast<int32_t>(load<int16_t>(kPanelDigits + 2 * ones)), value_x(2),
                      value_y(2, kValueRow), kUnitScale, kUnitScale, onesDepth, alpha);
            call_game(kPanelFinish, kFinishArgument);
            break;
        }
        case 21: draw_title(17912, 208.0f); break;
        default: break;  // 0 and anything above 21: frame only
    }
    return result;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11AB6C, vmu_draw_block_meter, game::save::draw_block_meter)
VS2_GAME_FUNCTION(0x0C11B3D0, vmu_draw_panel, game::save::draw_message_panel)
VS2_GAME_FUNCTION(0x0C11C4F2, vmu_slot_select_update, game::save::draw_slot_select)
