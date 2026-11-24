// The six slot entries of a HUD panel record (two sides of three slots; 32-byte entries from +72, 96 bytes per
// side): their state word, their shape and their place on screen.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"

namespace vs2::game::hud {

// For each side and slot: sets the slot's state word to the panel's word +4 (player_set_slot_state_word), its
// flag +16 to 1 for the middle slot, its three halfwords from the slot's 6-byte entry of 0C192EB4
// (util_copy_short3), then its position (util_set_xy) - x from the side's column (0C192E78) plus the slot's
// offset (0C192E80), y 53 below the screen origin (gd_status_second_word_get; 53 itself in the match state's
// mode 11) - and finally clears the flag again.
void panel_slot_state_update(ContextPointer context, uint32_t panel) {
    constexpr uint32_t kScreenOriginY = 0x0C12251A;       // gd_status_second_word_get()
    constexpr uint32_t kSetStateWord = 0x0C09C6DE;     // player_set_slot_state_word(slot, word)
    constexpr uint32_t kCopyShort3 = 0x0C09C752;       // util_copy_short3(slot, source)
    constexpr uint32_t kSetXy = 0x0C09C768;            // util_set_xy(slot, x, y)
    constexpr uint32_t kSideColumns = 0x0C192E78;      // u32 per side
    constexpr uint32_t kSlotOffsets = 0x0C192E80;      // u32 per slot
    constexpr uint32_t kSlotShapes = 0x0C192EB4;       // three s16 per slot
    constexpr uint32_t kStateMode = 16;                // s16 of the match state
    constexpr int16_t kFixedRowMode = 11;
    constexpr uint32_t kPanelStateWord = 4, kSlots = 72, kSideBytes = 96, kSlotBytes = 32, kSlotFlag = 16;
    constexpr uint32_t kRowOffset = 53;
    constexpr uint32_t kSides = 2, kSlotsPerSide = 3, kMiddleSlot = 1;

    GuestFrame frame(36);   // saved r8..r13 and pr; the row and the side's column pointer
    uint32_t row = kRowOffset;
    if (load<int16_t>(match::MatchContext(context).match_state() + kStateMode) != kFixedRowMode) {
        row = call_game<uint32_t>(kScreenOriginY) + kRowOffset;
    }
    store<uint32_t>(frame[0], row);
    for (uint32_t side = 0;;) {
        store<uint32_t>(frame[4], kSideColumns + 4 * side);
        for (uint32_t slot = 0;;) {
            const uint32_t entry = panel + kSlots + kSideBytes * side + kSlotBytes * slot;
            call_game(kSetStateWord, entry, load<uint32_t>(panel + kPanelStateWord));
            store<uint32_t>(entry + kSlotFlag, slot == kMiddleSlot ? 1 : 0);
            call_game(kCopyShort3, entry, kSlotShapes + 6 * slot);
            const uint32_t x = load<uint32_t>(kSlotOffsets + 4 * slot) + load<uint32_t>(load<uint32_t>(frame[4]));
            call_game(kSetXy, entry, x, load<uint32_t>(frame[0]));
            store<uint32_t>(entry + kSlotFlag, 0);
            if (++slot >= kSlotsPerSide) break;
            loop_back_edge(0x0C09ACBE);
        }
        if (++side >= kSides) break;
        loop_back_edge(0x0C09ACA4);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09AC76, hud_panel_slot_state_update, game::hud::panel_slot_state_update)
