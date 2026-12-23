// The per-frame update of the competition (bracket) screen.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"

namespace vs2::game::hud {
namespace {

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
        call::competition_play_bracket_round(screen);
        if (load<uint8_t>(screen + kScreenSetupPending) == 1) {
            call::competition_setup_entry_order(screen);
            store<uint8_t>(screen + kScreenSetupPending, 0);
        }
        call::hud_slot_cursor_sync(screen);
        for (int32_t row = 0; row < kOwnerRows; ++row) call::hud_draw_owner_row(screen, row);
        call::hud_draw_state_row(screen, 0);
    }
    const uint32_t round = load<uint8_t>(load<uint32_t>(context.address + kContextMatch) + kMatchRound);
    const int32_t sprite = load<int16_t>(kRoundSprites + 2 * round);
    call::sprite_layer_alloc.tail(kTitleLayer, kTitleKind, kTitleCount, sprite);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C108774, hud_competition_screen_frame, game::hud::competition_screen_frame)
