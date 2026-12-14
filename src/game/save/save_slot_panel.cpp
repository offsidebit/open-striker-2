// One save slot's panel of the save option screen (save_draw_slot_panel, drawn by save_draw_option_panel for each
// slot): six option rows with their labels and values (the selected row pulses), three choice rows, the slot's file
// information lines, and the slot's frame, dimmed or framed by the slot's state.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPadPortGet = 0x0C1233B4;        // pad_port_get(port) -> the port's state record
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;  // hud_draw_sprite_scaled(sprite, x, y, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(sprite, x, y, z)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha)

// Game data.
constexpr uint32_t kSlotHidden = 0x0C1A076E;        // byte per slot: nonzero skips the panel body
constexpr uint32_t kSlotState = 0x0C1A076C;         // byte per slot: 1 while the slot's options are being edited
constexpr uint32_t kSlotBusy = 0x0C2DB4A2;          // byte per slot: nonzero while the slot is busy
constexpr uint32_t kRowValueIndex = 0x0C1A06C0;     // s8 per row: the option index each row shows
constexpr uint32_t kRowValueIndexWide = 0x0C1A06C6; // the same for a port whose state word is 2047
constexpr uint32_t kSlotOptions = 0x0C361F18;       // 8 bytes per slot: s8 value of each option
constexpr uint32_t kValueSprites = 0x0C1A06EE;      // s16 per value: sprite of a value
constexpr uint32_t kValueSpritesEdit = 0x0C1A06E4;  // the same while the slot is being edited
constexpr uint32_t kValueSpritesPulse = 0x0C1A06F8; // the same for the selected row
constexpr uint32_t kChoiceSprites = 0x0C1A06D8;     // s16 per choice row
constexpr uint32_t kChoiceSpritesPulse = 0x0C1A06DE;
constexpr uint32_t kInfoSpriteLists = 0x0C1A06B8;   // word per slot: address of the s16 sprites of its info lines
constexpr uint32_t kSpriteRects = 0x0C1A2A98;       // 6-byte sprite rectangles; byte +4 is the width in cells
constexpr uint32_t kRectA = 22302;                  // offsets in kSpriteRects of rectangles read below
constexpr uint32_t kRectB = 22320;
constexpr uint32_t kRectC = 22350;                  // the original reads its width byte as offset 22354
constexpr uint32_t kRectD = 21846;                  // the original reads its width byte as offset 21850
constexpr uint32_t kRectBytes = 6, kRectWidth = 4;
constexpr uint32_t kSpriteIdMask = 0xFFFFBFFF;      // clears the sprite id's flag bit 14

// The context's match state (+52) and its s32 frame count (+44).
constexpr uint32_t kMatchState = 52, kStateFrames = 44;

constexpr uint32_t kWideStateWord = 2047;
constexpr int32_t kRows = 6, kChoiceRows = 3;
constexpr uint32_t kSelectedSprite = 20104;         // and 20105 after it
constexpr uint32_t kSlotTitleFirst = 20109, kSlotTitleOther = 20110;
constexpr uint32_t kFrameSprite = 17856;

constexpr float kSlotHeight = 200.0f;
constexpr float kCell = 8.0f;
constexpr float kRowZ = 0x1.0385c4p-9f;       // 0.00198 as stored (0x3B01C2E2)
constexpr float kSelectedZ = 0x1.023638p-9f;  // 0.00197 as stored (0x3B011B1C)
constexpr float kBusyZ = 0x1.02ddfcp-9f;      // 0.001975 as stored (0x3B016EFE)
constexpr float kEditZ = 0x1.042d88p-9f;      // 0.001985 as stored (0x3B0216C4)
constexpr float kPulseFloor = 0x1.999998p-2f; // 0.4 as stored (0x3ECCCCCC)
constexpr float kFrameAlpha = 0x1.333332p-2f; // 0.3 as stored (0x3E999999)
constexpr float kPulseRange = 50.0f;
constexpr int32_t kPulsePeriod = 60, kPulseMiddle = 30;

constexpr uint32_t kRowLoop = 0x0C11135E, kChoiceLoop = 0x0C11159A;

// The pulsing opacity of a selected item: |((frames + bias) mod 60) - 30| / 50 + 0.4 (math_mod_int).
float pulse(ContextPointer context, int32_t bias) {
    const int32_t frames = load<int32_t>(load<uint32_t>(context.address + kMatchState) + kStateFrames);
    const float phase = static_cast<float>(game_mod(static_cast<int32_t>(static_cast<uint32_t>(frames) + static_cast<uint32_t>(bias)), kPulsePeriod) - kPulseMiddle);
    return std::fabs(phase) / kPulseRange + kPulseFloor;
}

// The s16 sprite id at `table` + 2 * index, sign-extended (mov.w) as the original passes it.
uint32_t sprite_at(uint32_t table, uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * index)));
}

// The width byte (+4) of the sprite rectangle at `offset` in kSpriteRects.
uint32_t rect_width(uint32_t offset) { return load<uint8_t>(kSpriteRects + offset + kRectWidth); }

}  // namespace

// save_draw_slot_panel(slot, selectedRow) on the caller's context (its match state's frame count drives the pulse).
// The panel of slot `slot` lies at y = slot * 200. Its body is skipped when the slot's kSlotHidden byte is set; the
// frame drawn at the end (a tail call to hud_draw_sprite_alpha) depends on the slot's busy and edit state.
void draw_slot_panel(uint32_t slot, uint32_t selectedRow, ContextPointer context) {
    const int32_t selected = static_cast<int8_t>(selectedRow);   // kept as a byte in the frame (mov.b)
    const float top = static_cast<float>(static_cast<int32_t>(slot)) * kSlotHeight;
    {
        // r8..r13, fr12..fr15, pr and 44 bytes of locals.
        GuestFrame frame(88);
        if (load<int8_t>(kSlotHidden + slot) == 0) {
            const uint32_t port = call_game<uint32_t>(kPadPortGet, slot);
            const uint32_t options = kSlotOptions + slot * 8;
            const uint32_t state = kSlotState + slot;
            float x = 224.0f;
            float y = top + 72.0f;
            // The six option rows: the label (its x shifted by the label's width on the first row) and the value.
            for (int32_t row = 0;; ) {
                const uint32_t indices = load<uint32_t>(port) == kWideStateWord ? kRowValueIndexWide : kRowValueIndex;
                const uint32_t option = signed_index(load<int8_t>(indices + row));
                const uint32_t value = signed_index(load<int8_t>(options + option));
                float alpha = 1.0f;
                uint32_t sprite;
                if (load<int8_t>(state) == 1) {
                    if (row == selected) {
                        sprite = sprite_at(kValueSpritesPulse, value);
                        alpha = pulse(context, kPulseMiddle);
                    } else {
                        sprite = sprite_at(kValueSpritesEdit, value);
                    }
                } else {
                    sprite = sprite_at(kValueSprites, value);
                }
                float labelX;
                if (row == 0) {
                    const uint32_t rect = (static_cast<uint16_t>(sprite) & kSpriteIdMask) * kRectBytes;
                    x -= static_cast<float>(static_cast<int32_t>(rect_width(rect) + 1)) * kCell;
                    labelX = x;
                    switch (static_cast<int32_t>(value)) {
                    case 0: x -= 1.0f; break;
                    case 1: x -= 5.0f; break;
                    case 3: x += 4.0f; break;
                    case 4: x -= 4.0f; break;
                    default: break;
                    }
                } else {
                    labelX = x;
                    switch (static_cast<int32_t>(value)) {
                    case 1: x += 1.0f + 1.0f; break;
                    case 4: x += 5.0f; break;
                    default: break;
                    }
                }
                call_game(kDrawSpriteScaled, sprite, x, y, kRowZ, alpha);
                if (row == selected && load<int8_t>(state) == 1) {
                    if (row == 0) {
                        const int32_t cells = static_cast<int32_t>(rect_width(kRectA) + rect_width(kRectB) * 2 - 1);
                        labelX = -(static_cast<float>(cells) * kCell) + 224.0f;
                    } else {
                        labelX -= static_cast<float>(static_cast<int32_t>(rect_width(kRectB))) * kCell;
                    }
                    call_game(kDrawSpriteScaled, kSelectedSprite, labelX, y, kSelectedZ, alpha);
                    const int32_t cells = static_cast<int32_t>(rect_width(kRectA) + rect_width(kRectB));
                    labelX = kCell * static_cast<float>(cells) + labelX;
                    call_game(kDrawSpriteScaled, kSelectedSprite + 1, labelX, y, kSelectedZ, alpha);
                }
                x = 424.0f;
                if (row != 0) y = y + (row == 1 ? 48.0f : 32.0f);
                if (++row >= kRows) break;
                loop_back_edge(kRowLoop);
            }

            // The slot's title and the three choice rows (the selected one pulses while the slot is idle).
            constexpr float kChoiceX = 72.0f;
            float choiceY = top + 104.0f;
            call_game(kDrawUnitSprite, slot == 0 ? kSlotTitleFirst : kSlotTitleOther, 64.0f, choiceY, kRowZ);
            for (int32_t row = 0;; ) {
                choiceY = choiceY + 32.0f;
                float alpha = 1.0f;
                uint32_t sprite;
                if (row == selected && load<int8_t>(state) == 0 && load<int8_t>(kSlotBusy + slot) == 0) {
                    sprite = sprite_at(kChoiceSpritesPulse, static_cast<uint32_t>(row));
                    alpha = pulse(context, 0);
                } else {
                    sprite = sprite_at(kChoiceSprites, static_cast<uint32_t>(row));
                }
                call_game(kDrawSpriteScaled, sprite, kChoiceX, choiceY, kRowZ, alpha);
                if (++row >= kChoiceRows) break;
                loop_back_edge(kChoiceLoop);
            }

            // The slot's information lines: seven sprites from the slot's list.
            uint32_t list = load<uint32_t>(kInfoSpriteLists + slot * 4);
            const auto next = [&] {
                const uint32_t sprite = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(list)));
                list += 2;
                return sprite;
            };
            float infoX = kCell * static_cast<float>(static_cast<int32_t>(rect_width(kRectC) - 1)) + 72.0f;
            const float infoY = top + 128.0f;
            float lineY = infoY;
            call_game(kDrawSpriteAlpha, next(), infoX, infoY, 7.0f, 1.0f, kRowZ, 1.0f);
            infoX = infoX + 56.0f;
            call_game(kDrawUnitSprite, next(), infoX, lineY, kRowZ);
            lineY = lineY + kCell;
            call_game(kDrawSpriteAlpha, next(), infoX, lineY, 1.0f, 11.0f, kRowZ, 1.0f);
            lineY = lineY + 88.0f;
            call_game(kDrawUnitSprite, next(), infoX, lineY, kRowZ);
            call_game(kDrawSpriteAlpha, next(), 72.0f, lineY,
                      static_cast<float>(static_cast<int32_t>(rect_width(kRectD))), 1.0f, kRowZ, 1.0f);
            call_game(kDrawUnitSprite, next(), 64.0f, lineY, kRowZ);
            call_game(kDrawSpriteAlpha, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(list))), 64.0f, infoY,
                      1.0f, 12.0f, kRowZ, 1.0f);
        }
        if (load<int8_t>(kSlotBusy + slot) == 0 && load<int8_t>(kSlotState + slot) != 1) return;
    }
    if (load<int8_t>(kSlotBusy + slot) != 0) {
        tail_call_game(kDrawSpriteAlpha, kFrameSprite, 24.0f, top + 64.0f, 74.0f, 23.0f, kBusyZ, kFrameAlpha);
        return;
    }
    const float width = static_cast<float>(static_cast<int32_t>(rect_width(kRectD) + 2));
    tail_call_game(kDrawSpriteAlpha, kFrameSprite, 64.0f, top + 128.0f, width, 13.0f, kEditZ, kFrameAlpha);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1112D8, save_draw_slot_panel, game::save::draw_slot_panel)
