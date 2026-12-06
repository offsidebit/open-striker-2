// Sprite slots that slide in at the end of a match half and in the penalty shoot-out result: placed from a countdown,
// and the team statistics panel placed under them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;   // gfx_set_slot_position(slot, x, y)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;  // sprite_layer_alloc(layer, x, y, frame)

// The match state the context keeps at +52.
uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + 52); }

// (span - size) / 2 rounded toward zero, as the original's addc/shar does.
int32_t centred_on(int32_t span, uint32_t size) {
    const int32_t margin = span - static_cast<int32_t>(size);
    return (margin + (0 > margin ? 1 : 0)) >> 1;
}

}  // namespace

// hud_place_slot_for_mode: the slide-in countdown (s32 at 0C2E4730) against the start the match state's s16 at +16
// gives (660 in mode 16, 290 in mode 14, 99 in mode 9, else 0): while it is within 8..40 below the start, slot 3
// sits at x = 4 * (start - countdown - 8); while within 16..80 below, slot 5 at 4 * (start - countdown - 16). The
// countdown then steps down, stopping at 0.
void place_slot_for_mode(ContextPointer context) {
    constexpr uint32_t kCountdown = 0x0C2E4730;   // s32
    GuestFrame frame(16);   // saved r13, r12, r11 and pr
    int32_t start = 0;
    switch (load<int16_t>(match_state(context) + 16)) {
    case 16:
        start = 660;
        break;
    case 14:
        start = 290;
        break;
    case 9:
        start = 99;
        break;
    default:
        break;
    }
    int32_t countdown = load<int32_t>(kCountdown);
    if (!(countdown >= start - 8) && countdown >= start - 40)
        call_game(kSetSlotPosition, 3u, (static_cast<uint32_t>(start) - static_cast<uint32_t>(countdown) - 8) << 2, 0u);
    countdown = load<int32_t>(kCountdown);
    if (!(countdown >= start - 16) && countdown >= start - 80)
        call_game(kSetSlotPosition, 5u, (static_cast<uint32_t>(start) - static_cast<uint32_t>(countdown) - 16) << 2, 0u);
    const uint32_t next = load<uint32_t>(kCountdown) - 1;
    store<uint32_t>(kCountdown, next);
    if (static_cast<int32_t>(next) < 0) store<int32_t>(kCountdown, 0);
}

// hud_place_team_stats_slot: in mode 9 (the match state's s16 at +18) puts slots 2 and 3 at the origin; draws the
// team statistics panel from the bytes at 0C2E674C..4E with that mode flag (2 in mode 9, else 0) and the stacked
// arguments 62 and 10, and places sprite 17156 centred on the 80 x 60 screen by its layout entry (0C1A3CB0), as a
// tail call.
void place_team_stats_slot(ContextPointer context) {
    constexpr uint32_t kDrawTeamStatsPanel = 0x0C0EB610;   // hud_draw_team_stats_panel(a, b, c, mode, [stack] 62, 10)
    constexpr uint32_t kStatsBytes = 0x0C2E674C;           // three u8
    constexpr uint32_t kPanelLayout = 0x0C1A3CB0;          // layout entry: width at +4, height at +5
    constexpr uint32_t kPanelSprite = 17156;
    constexpr int16_t kMode9 = 9;
    uint32_t x, y;
    {
        GuestFrame frame(12);   // saved r13, pr and a local
        uint32_t mode = 0;
        if (load<int16_t>(match_state(context) + 18) == kMode9) {
            call_game(kSetSlotPosition, 2u, 0u, 0u);
            call_game(kSetSlotPosition, 3u, 0u, 0u);
            mode = 2;
        }
        {
            PushedWords pushed{10u, 62u};
            call_game(kDrawTeamStatsPanel, static_cast<uint32_t>(load<uint8_t>(kStatsBytes)),
                      static_cast<uint32_t>(load<uint8_t>(kStatsBytes + 1)),
                      static_cast<uint32_t>(load<uint8_t>(kStatsBytes + 2)), mode & 0xFF);
        }
        store<uint32_t>(frame[0], kPanelLayout);
        y = static_cast<uint32_t>(centred_on(60, load<uint8_t>(kPanelLayout + 5)));
        x = static_cast<uint32_t>(centred_on(80, load<uint8_t>(load<uint32_t>(frame[0]) + 4)));
    }
    tail_call_game(kSpriteLayerAlloc, 0u, x, y, kPanelSprite);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EC074, hud_place_slot_for_mode, game::hud::place_slot_for_mode)
VS2_GAME_FUNCTION(0x0C0EB0FC, hud_place_team_stats_slot, game::hud::place_team_stats_slot)
