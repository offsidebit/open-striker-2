// save_slot_entry_step: the buttons of one port on the two-player option panel of the save screen (stepped by
// save_draw_option_panel). The port's cursor picks one of three entries: 0 resets the port's button assignments to
// the defaults (save_init_slot_entry), 1 opens the assignment editor, 2 marks the port ready. A (bit 4 of the
// port's 16 pressed bits, with none of 0x703 held) acts on the entry or, in the editor, leaves it keeping the edited
// assignments; B (bit 2, with none of 0x705 held) leaves the editor restoring the stat bytes
// (match_store_stat_bytes), or marks the port ready - or, once ready, takes it back. Returns the port's new cursor.
//
// "Ready" also marks the other port ready when that port is not in its editor and its cursor (the third argument)
// is on entry 2.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPlayEffect = 0x0C11603E;       // snd_play_se_command_2(effect)
constexpr uint32_t kInitSlotEntry = 0x0C110E3C;    // save_init_slot_entry(port)
constexpr uint32_t kStoreStatBytes = 0x0C110D84;   // match_store_stat_bytes(port)

// Screen state (see save_select_screen.cpp).
constexpr uint32_t kEditing = 0x0C1A076C;          // bytes per port: nonzero while the assignment editor is open
constexpr uint32_t kPortState = 0x0C2DB4A0 + 2;    // bytes per port: 0 choosing, 1 ready, 2 waiting for its pad
constexpr uint32_t kAssignments = 0x0C361F18;      // 8 bytes per port: the assignment table being edited
constexpr uint32_t kSavedAssignments = 0x0C2DB4B4 + 2;  // its copy
constexpr uint32_t kAssignmentBytes = 8;

constexpr uint32_t kCtxHeld = 60, kCtxPressed = 68;     // words: 16 button bits per port
constexpr uint32_t kButtonA = 0x4, kButtonB = 0x2;
constexpr uint32_t kBlockersA = 0x703, kBlockersB = 0x705;

constexpr uint32_t kEffectEnter = 289, kEffectReady = 282, kEffectReadyNext = 283, kEffectBack = 290;

constexpr uint32_t kCopyLoop = 0x0C11121A;         // head of the assignment copy loop

constexpr uint32_t kEntryDefaults = 0, kEntryEditor = 1;
constexpr int8_t kEntryReady = 2;

}  // namespace

// save_slot_entry_step(port, cursor, other port's cursor) -> cursor. The context (r14) holds the pad words.
uint32_t slot_entry_step(uint32_t port, uint32_t cursor, uint32_t otherCursor, ContextPointer context) {
    GuestFrame frame(36);   // r13, r12, r11, r10, r9, r8, pr and two words of locals
    const uint32_t ownState = kPortState + port;
    const uint32_t otherPort = port ^ 1;
    const int8_t editing = load<int8_t>(kEditing + port);
    const uint32_t shift = port << 4;
    const uint32_t pressed = context.address + kCtxPressed, held = context.address + kCtxHeld;

    // The other port follows into "ready" when it is not editing and its cursor is on the ready entry.
    const auto other_follows = [&] {
        return load<int8_t>(kEditing + otherPort) == 0 && static_cast<int8_t>(otherCursor) == kEntryReady;
    };

    if (load<int8_t>(ownState) != 0) {
        // Ready (or waiting): B takes the port back to choosing, or keeps it ready with the other one.
        if ((load<uint32_t>(pressed) & logical_shift(kButtonB, shift)) == 0) return cursor;
        if ((load<uint32_t>(held) & logical_shift(kBlockersB, shift)) != 0) return cursor;
        if (other_follows()) {
            store<uint8_t>(kPortState + otherPort, 1);
            store<uint8_t>(ownState, 1);
        } else {
            store<uint8_t>(ownState, 0);
        }
        call_game(kPlayEffect, kEffectBack);
        return 2;
    }

    if ((load<uint32_t>(pressed) & logical_shift(kButtonA, shift)) != 0 &&
        (load<uint32_t>(held) & logical_shift(kBlockersA, shift)) == 0) {
        if (editing == 0) {
            const int8_t entry = static_cast<int8_t>(cursor);
            if (entry == static_cast<int8_t>(kEntryDefaults)) {
                call_game(kInitSlotEntry, port);
                call_game(kPlayEffect, kEffectEnter);
                return cursor;
            }
            if (entry == static_cast<int8_t>(kEntryEditor)) {
                store<uint8_t>(kEditing + port, 1);
                call_game(kPlayEffect, kEffectEnter);
                return 0;
            }
            // Entry 2 (and any other): ready.
            if (other_follows()) store<uint8_t>(kPortState + otherPort, 1);
            store<uint8_t>(ownState, 1);
            call_game(kPlayEffect, kEffectReady);
            call_game(kPlayEffect, kEffectReadyNext);
            return cursor;
        }
        // A in the editor: leave it and keep the edited assignments.
        store<uint8_t>(kEditing + port, 0);
        call_game(kPlayEffect, kEffectEnter);
        const uint32_t row = port << 3;
        for (int32_t i = 0; i < static_cast<int32_t>(kAssignmentBytes); ++i) {
            loop_back_edge(kCopyLoop);   // the loop's test comes first, its safe point on every pass
            const uint32_t offset = static_cast<uint32_t>(i);
            store<uint8_t>(kSavedAssignments + row + offset, load<uint8_t>(kAssignments + row + offset));
        }
        return 1;
    }

    if ((load<uint32_t>(pressed) & logical_shift(kButtonB, shift)) == 0) return cursor;
    if ((load<uint32_t>(held) & logical_shift(kBlockersB, shift)) != 0) return cursor;
    if (editing == 1) {
        // B in the editor: leave it and restore the stat bytes.
        store<uint8_t>(kEditing + port, 0);
        call_game(kPlayEffect, kEffectBack);
        call_game(kStoreStatBytes, port);
        return 1;
    }
    if (other_follows()) store<uint8_t>(kPortState + otherPort, 1);
    store<uint8_t>(ownState, 1);
    call_game(kPlayEffect, kEffectBack);
    return 2;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C111126, save_slot_entry_step, game::save::slot_entry_step)
