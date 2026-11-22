// The per-frame update of the competition (bracket) screen.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kPlayBracketRound = 0x0C108D46;  // competition_play_bracket_round(screen)
constexpr uint32_t kSetupEntryOrder = 0x0C1087CC;   // competition_setup_entry_order(screen)
constexpr uint32_t kCursorSync = 0x0C108B8C;        // hud_slot_cursor_sync(screen)
constexpr uint32_t kDrawOwnerRow = 0x0C109468;      // hud_draw_owner_row(screen, row)
constexpr uint32_t kDrawStateRow = 0x0C10931C;      // hud_draw_state_row(screen, row)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;  // sprite_layer_alloc(layer, kind, count, sprite)

constexpr uint32_t kScreenSetupPending = 161;       // u8: 1 until the entry order is set up
constexpr int32_t kOwnerRows = 16;

constexpr uint32_t kContextMatch = 12;              // context word: the match record; u8 +11 is the round
constexpr uint32_t kMatchRound = 11;
constexpr uint32_t kRoundSprites = 0x0C17B340;      // s16 per round
constexpr int32_t kTitleLayer = 0, kTitleKind = 54, kTitleCount = 4;

}  // namespace

// hud_competition_screen_frame @0C108774: plays the bracket round, sets up the entry order once, syncs the cursor,
// draws the 16 owner rows and the state row, then (a tail call in the original) allocates the round's title
// sprite. The two competition calls read fr8 as their caller left it; nothing here touches it.
void competition_screen_frame(uint32_t screen, ContextPointer context) {
    {
        GuestFrame frame(16);   // three registers and pr
        call_game(kPlayBracketRound, screen);
        if (load<uint8_t>(screen + kScreenSetupPending) == 1) {
            call_game(kSetupEntryOrder, screen);
            store<uint8_t>(screen + kScreenSetupPending, 0);
        }
        call_game(kCursorSync, screen);
        for (int32_t row = 0; row < kOwnerRows; ++row) call_game(kDrawOwnerRow, screen, row);
        call_game(kDrawStateRow, screen, 0);
    }
    const uint32_t round = load<uint8_t>(load<uint32_t>(context.address + kContextMatch) + kMatchRound);
    const int32_t sprite = load<int16_t>(kRoundSprites + 2 * round);
    tail_call_game(kSpriteLayerAlloc, kTitleLayer, kTitleKind, kTitleCount, sprite);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C108774, hud_competition_screen_frame, game::hud::competition_screen_frame)
