// The two-player option panel of the save screen (save_draw_option_panel, a menu step reached through
// menu_jump_entry_9_thunk): each port moves its cursor (save_handle_select_input), its slot entry is stepped
// (save_slot_entry_step), its "ready" sprites are drawn (save_draw_select_sprites) and its slot panel
// (save_draw_slot_panel). Once both ports are ready the panel fades out over 12 frames and, when it closed with both
// confirmed, the chosen assignments are copied and reported (save_update_record).
//
// Per-port bytes at 0x0C2DB4A0: +0/+1 the cursor of port 0/1, +2/+3 the port's state (0 choosing, 1 confirmed,
// 2 waiting for its controller).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPadPortGet = 0x0C1233B4;          // pad_port_get(port) -> the port's state record
constexpr uint32_t kDrawMeterSprites = 0x0C110ADC;    // match_draw_meter_sprites(port, kind)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;      // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;     // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kPlayEffect = 0x0C11603E;          // snd_play_se_command_2(effect)
constexpr uint32_t kHandleSelectInput = 0x0C110FEE;   // save_handle_select_input(port, cursor) -> cursor
constexpr uint32_t kSlotEntryStep = 0x0C111126;       // save_slot_entry_step(port, cursor, other cursor) -> cursor
constexpr uint32_t kDrawSelectSprites = 0x0C110EE8;   // save_draw_select_sprites(port)
constexpr uint32_t kDrawSlotPanel = 0x0C1112D8;       // save_draw_slot_panel(port, cursor)
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;     // hud_place_panel_cells(layer)
constexpr uint32_t kUpdateRecord = 0x0C1117F2;        // save_update_record(port)

// Screen state.
constexpr uint32_t kPortBytes = 0x0C2DB4A0;           // bytes: cursors (+0, +1), port states (+2, +3)
constexpr uint32_t kPortState = kPortBytes + 2;
constexpr uint32_t kPanelPhase = 0x0C29DD24;          // byte: 0 choosing, 1/other fading, 3 closed and confirmed
constexpr uint32_t kFadeTimer = 0x0C29DD20;           // word: frames of the fade
constexpr uint32_t kSelectedShown = 0x0C1A076E;       // bytes per port: 1 while the "selected" sprites are shown
constexpr uint32_t kAlternateMode = 0x0C1A076C;       // bytes per port: nonzero = the other cursor layout
constexpr uint32_t kAssignments = 0x0C361F18;         // 8 bytes per port: the assignment table being edited
constexpr uint32_t kSavedAssignments = 0x0C2DB4B6;    // its copy (16 bytes)
constexpr uint32_t kIndexTableArcade = 0x0C1A06C6;    // per cursor: index into the port's assignments (pad 2047)
constexpr uint32_t kIndexTableOther = 0x0C1A06C0;     // the same for other controllers
constexpr uint32_t kContextButtons = 68;              // context word: pressed buttons, 16 bits per port
constexpr uint32_t kContextScene = 52;                // context word: the scene record (halfword at +6)

// Pad identifiers (first word of the pad record) and button bits (shifted by 16 * port).
constexpr uint32_t kPadStandard = 0x000F06FE;
constexpr uint32_t kPadArcade = 2047;
constexpr uint32_t kPadAbsent = static_cast<uint32_t>(-2);
constexpr uint32_t kPadNotReadyBit = 2;               // word at +4 of the pad record
constexpr uint32_t kButtonUp = 16, kButtonDown = 32, kButtonLeft = 64, kButtonRight = 128;

constexpr uint32_t kEffectMove = 292, kEffectChange = 293;

constexpr float kSpriteZ = 0x1.04d55p-9f;             // 0.00198999979 (0x3B026AA8)
constexpr float kPromptZ = 0x1.023638p-9f;            // 0.00196999963 (0x3B011B1C)
constexpr float kFadeZ = 0x1.003ee8p-9f;              // 0.00195499975 (0x3B001F74)
constexpr float kFrameZ = 0x1.057d14p-9f;             // 0.00199499959 (0x3B02BE8A)
constexpr float kFrameAlpha = 0x1.333332p-2f;         // 0.3 as the game stores it (0x3E999999)
static_assert(__builtin_bit_cast(uint32_t, kSpriteZ) == 0x3B026AA8u);
static_assert(__builtin_bit_cast(uint32_t, kPromptZ) == 0x3B011B1Cu);
static_assert(__builtin_bit_cast(uint32_t, kFadeZ) == 0x3B001F74u);
static_assert(__builtin_bit_cast(uint32_t, kFrameZ) == 0x3B02BE8Au);
static_assert(__builtin_bit_cast(uint32_t, kFrameAlpha) == 0x3E999999u);

}  // namespace

// save_draw_select_sprites: the "ready" sprites of `port`, on the row 8 * (25 * port + 10). A standard pad that is
// ready draws the meter (kind 0) and sprite 19961; an arcade stick the meter (kind 1) and sprite 19962; both then
// mark the port's state 0 unless it is 1 (confirmed). A missing pad shows the two "insert" prompts and marks the
// port's selected flag; any other pad leaves the state at 2 (waiting).
void draw_select_sprites(uint32_t port) {
    GuestFrame frame(28);   // r13, r12, r11, fr15, fr14, pr, macl
    SavedMacl savedMacl;
    const uint32_t pad = call_game<uint32_t>(kPadPortGet, port);
    const uint32_t row = multiply_32(25, port);
    store<uint8_t>(kSelectedShown + port, 0);
    const float y = static_cast<float>(static_cast<int32_t>(row + 10)) * 8.0f;
    float z = kSpriteZ;

    bool drawn = false;
    if (load<uint32_t>(pad) == kPadStandard && (load<uint32_t>(pad + 4) & kPadNotReadyBit) == 0) {
        call_game(kDrawMeterSprites, port, 0u);
        call_game(kDrawUnitSprite, 19961u, 216.0f, y, z);
        drawn = true;
    } else if (load<uint32_t>(pad) == kPadArcade) {
        call_game(kDrawMeterSprites, port, 1u);
        call_game(kDrawUnitSprite, 19962u, 224.0f, y, z);
        drawn = true;
    }
    if (drawn) {
        if (load<int8_t>(kPortState + port) != 1) store<uint8_t>(kPortState + port, 0);
        return;
    }
    if (load<uint32_t>(pad) == kPadAbsent) {
        z = kPromptZ;
        call_game(kDrawUnitSprite, 20098u, 200.0f, y + 24.0f, z);
        call_game(kDrawUnitSprite, 20095u, 296.0f, y + 72.0f, z);
        store<uint8_t>(kSelectedShown + port, 1);
    }
    store<uint8_t>(kPortState + port, 2);
}

// save_handle_select_input: moves the cursor `cursor` of `port` with the buttons pressed this frame (the context
// word at +68, 16 bits per port) and returns it. Nothing moves while the port is confirmed. In the normal layout
// up/down step the cursor within 0..2 (sound 292); in the alternate layout up/down cycle it through 0..5 (sound
// 292) and right/left cycle the assignment the cursor points at through 0..4 (+1 / +4 mod 5, sound 293).
uint32_t handle_select_input(uint32_t port, uint32_t cursor, ContextPointer context) {
    GuestFrame frame(12);   // r13, r12, pr
    const uint32_t pad = call_game<uint32_t>(kPadPortGet, port);
    if (load<int8_t>(kPortState + port) != 0) return cursor;
    const uint32_t shift = port << 4;
    const uint32_t buttons = context.address + kContextButtons;

    if (load<int8_t>(kAlternateMode + port) == 0) {
        if ((load<uint32_t>(buttons) & logical_shift(kButtonUp, shift)) != 0 && static_cast<int8_t>(cursor) > 0) {
            cursor -= 1;
        } else {
            if ((load<uint32_t>(buttons) & logical_shift(kButtonDown, shift)) == 0) return cursor;
            if (static_cast<int8_t>(cursor) >= 2) return cursor;
            cursor += 1;
        }
    } else {
        const int32_t value = static_cast<int8_t>(cursor);
        if ((load<uint32_t>(buttons) & logical_shift(kButtonUp, shift)) != 0) {
            cursor = static_cast<uint32_t>(game_mod(value + 5, 6));
        } else if ((load<uint32_t>(buttons) & logical_shift(kButtonDown, shift)) != 0) {
            cursor = static_cast<uint32_t>(game_mod(value + 1, 6));
        } else {
            const uint32_t assignments = kAssignments + port * 8;
            int32_t step;
            if ((load<uint32_t>(buttons) & logical_shift(kButtonRight, shift)) != 0) {
                step = 1;
            } else {
                if ((load<uint32_t>(buttons) & logical_shift(kButtonLeft, shift)) == 0) return cursor;
                step = 4;
            }
            const uint32_t table = load<uint32_t>(pad) == kPadArcade ? kIndexTableArcade : kIndexTableOther;
            const uint32_t entry = assignments + signed_index(load<int8_t>(table + static_cast<uint32_t>(value)));
            const int32_t changed = game_mod(load<int8_t>(entry) + step, 5);
            store<uint8_t>(entry, static_cast<uint8_t>(changed));
            call_game(kPlayEffect, kEffectChange);
            return cursor;
        }
    }
    call_game(kPlayEffect, kEffectMove);
    return cursor;
}

// save_draw_option_panel: one frame of the panel (see the top of the file). The context (r14) is passed on to the
// steps that read it.
void draw_option_panel(ContextPointer context) {
    GuestFrame frame(28);   // r13, r12, r11, r10, r9, fr15, pr
    constexpr float kOrigin = -1.0f;

    const int8_t phase = load<int8_t>(kPanelPhase);
    if (phase == 0) {
        store<uint8_t>(kPortBytes, static_cast<uint8_t>(call_game<uint32_t>(
                                       kHandleSelectInput, 0u, signed_index(load<int8_t>(kPortBytes)))));
        store<uint8_t>(kPortBytes + 1, static_cast<uint8_t>(call_game<uint32_t>(
                                           kHandleSelectInput, 1u, signed_index(load<int8_t>(kPortBytes + 1)))));
        {
            const uint32_t other = signed_index(load<int8_t>(kPortBytes + 1));
            const uint32_t own = signed_index(load<int8_t>(kPortBytes));
            store<uint8_t>(kPortBytes, static_cast<uint8_t>(call_game<uint32_t>(kSlotEntryStep, 0u, own, other)));
        }
        {
            const uint32_t own = signed_index(load<int8_t>(kPortBytes + 1));
            const uint32_t other = signed_index(load<int8_t>(kPortBytes));
            store<uint8_t>(kPortBytes + 1, static_cast<uint8_t>(call_game<uint32_t>(kSlotEntryStep, 1u, own, other)));
        }
        if (load<int8_t>(kPortState) == 1 && load<int8_t>(kPortState + 1) == 1) {
            store<uint8_t>(kPanelPhase, 1);
            store<uint32_t>(kFadeTimer, 0);
        }
    } else {
        const float fade = static_cast<float>(load<int32_t>(kFadeTimer)) / 12.0f;
        const float alpha = phase == 1 ? fade : 1.0f - fade;
        call_game(kDrawSpriteAlpha, 17856u, kOrigin, kOrigin, 80.0f, 60.0f, kFadeZ, alpha);
        const int32_t timer = load<int32_t>(kFadeTimer) + 1;
        store<int32_t>(kFadeTimer, timer);
        if (timer > 12) store<uint8_t>(kPanelPhase, load<int8_t>(kPanelPhase) == 1 ? 3 : 0);
    }

    call_game(kDrawSelectSprites, 0u);
    call_game(kDrawSelectSprites, 1u);
    if (load<int8_t>(kPortState + 1) + load<int8_t>(kPortState) == 3) {
        store<uint8_t>(kPortState, 1);
        store<uint8_t>(kPortState + 1, 1);
    }
    call_game(kDrawSlotPanel, 0u, signed_index(load<int8_t>(kPortBytes)));
    call_game(kDrawSlotPanel, 1u, signed_index(load<int8_t>(kPortBytes + 1)));
    call_game(kPlacePanelCells, 4u);
    call_game(kDrawSpriteAlpha, 17867u, kOrigin, kOrigin, 81.0f, 61.0f, kFrameZ, kFrameAlpha);

    if (load<int8_t>(kPanelPhase) == 3) {
        for (uint32_t i = 0; i < 8; ++i) {
            store<uint8_t>(kSavedAssignments + i, load<uint8_t>(kAssignments + i));
            store<uint8_t>(kSavedAssignments + 8 + i, load<uint8_t>(kAssignments + 8 + i));
        }
        call_game(kUpdateRecord, 0u);
        call_game(kUpdateRecord, 1u);
        store<uint16_t>(load<uint32_t>(context.address + kContextScene) + 6, 1);
        store<uint8_t>(kPortBytes, 1);
        store<uint8_t>(kPortBytes + 1, 0);
        store<uint8_t>(kPortBytes + 2, 0);
        store<uint8_t>(kPortBytes + 3, 0);
        store<uint8_t>(kPanelPhase, 0);
        store<uint32_t>(kFadeTimer, 2);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C110EE8, save_draw_select_sprites, game::save::draw_select_sprites)
VS2_GAME_FUNCTION(0x0C110FEE, save_handle_select_input, game::save::handle_select_input)
VS2_GAME_FUNCTION(0x0C11191C, save_draw_option_panel, game::save::draw_option_panel)
