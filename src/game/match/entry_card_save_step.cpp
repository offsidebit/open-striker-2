// Game phase 10's memory card save sub-step, run before the match is entered.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

// match_entry_card_save_step: while a card sync is pending (0C345FA6) steps it (vmu_card_sync_step(7)) and clears
// the flag once that reports done. Otherwise sets up the save panel - slot 4 at (0, 0), eight sprites (frames 35..42 on
// a 64 x {0, 32, 48, 56} grid) and sprite 17862 drawn at 0.7 alpha - copies the option bits of 0C1A08DC to the save
// flags (0C2DB4A1: bit 1 while the clock record's +8 is 1; 0C2DA62C: bit 0), updates save records 0 and 1 and advances
// the clock record's step counter (+6). Returns what the original leaves in r0 (the sync result, or the new counter).
int32_t entry_card_save_step(ContextPointer context) {
    constexpr uint32_t kSyncPending = 0x0C345FA6;   // u8
    constexpr uint32_t kSyncStep = 0x0C11E920;      // vmu_card_sync_step(mode) -> non-zero when done
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;  // gfx_set_slot_position(slot, x, y)
    constexpr uint32_t kSpriteAlloc = 0x0C122798;   // sprite_layer_alloc(layer, x, y, frame)
    constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
    constexpr uint32_t kSaveUpdateRecord = 0x0C1117F2;  // save_update_record(index)
    constexpr uint32_t kSaveFlags = 0x0C2DB4A0;     // two bytes
    constexpr uint32_t kOptionBits = 0x0C1A08DC;    // u8
    constexpr uint32_t kCardFlag = 0x0C2DA62C;      // u8
    constexpr uint32_t kCtxClock = 52, kClockMode = 8, kClockStep = 6;
    constexpr uint32_t kSyncMode = 7, kPanel = 4, kPanelAsset = 17862;
    constexpr uint32_t kFrameBytes = 20;  // r13, r12, r11, fr15 and pr
    struct Cell {
        uint32_t x, y, frame;
    };
    constexpr Cell kCells[] = {{0, 0, 35},  {64, 0, 36},  {0, 32, 37}, {64, 32, 38},
                               {0, 48, 39}, {64, 48, 40}, {0, 56, 41}, {64, 56, 42}};
    const GuestFrame frame(kFrameBytes);

    if (load<uint8_t>(kSyncPending) != 0) {
        const int32_t done = call_game<int32_t>(kSyncStep, kSyncMode);
        if (done != 0) store<uint8_t>(kSyncPending, 0);
        return done;
    }
    call_game<void>(kSetSlotPosition, kPanel, 0u, 0u);
    for (const Cell& cell : kCells) call_game<uint32_t>(kSpriteAlloc, kPanel, cell.x, cell.y, cell.frame);
    const float kMinusOne = -1.0f;
    const float kWidth = 81.0f, kHeight = 61.0f;                   // 0x42A20000, 0x42740000
    const float kDepth = 0x1.057D14p-9f;                           // 0.0019949996 (0x3B02BE8A)
    const float kAlpha = 0x1.666666p-1f;                           // 0.7 (0x3F333333)
    call_game<void>(kDrawSpriteAlpha, kPanelAsset, kMinusOne, kMinusOne, kWidth, kHeight, kDepth, kAlpha);
    store<uint8_t>(kSaveFlags, 0);
    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    const bool second = load<int16_t>(clock + kClockMode) == 1 && (load<uint8_t>(kOptionBits) & 2) != 0;
    store<uint8_t>(kSaveFlags + 1, second ? 1 : 0);
    store<uint8_t>(kCardFlag, (load<uint8_t>(kOptionBits) & 1) != 0 ? 1 : 0);
    call_game<void>(kSaveUpdateRecord, 0u);
    call_game<void>(kSaveUpdateRecord, 1u);
    const uint32_t record = load<uint32_t>(context.address + kCtxClock);
    const int32_t step = load<int16_t>(record + kClockStep) + 1;
    store<uint16_t>(record + kClockStep, static_cast<uint16_t>(step));
    return step;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A768A, match_entry_card_save_step, game::match::entry_card_save_step)
