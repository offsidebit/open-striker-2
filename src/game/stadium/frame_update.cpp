// The stadium's per-frame update and draw.
#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {

// stadium_frame_update(stadium): advances the stadium's two frame counters (+20, +24) - except during the first 181
// ticks of match phase 25, and only while the halfword 0C2D8198+280 has no bit above bit 0 - then, from the
// identity matrix, uploads the card palettes and draws the sections the stadium's layout byte (+0) selects. When
// the mode byte of the display record (context +36, +2) is 2 the routine at 0C0FD060 follows as a tail call.
void frame_update(ContextPointer context, uint32_t stadium) {
    constexpr uint32_t kUploadPalettes = 0x0C0FCEA8;       // hud_upload_card_palettes(stadium)
    constexpr uint32_t kDrawLayout0 = 0x0C0F9F68;          // stadium_draw_visible_sections_25862
    constexpr uint32_t kDrawLayout1 = 0x0C0FAB4C;          // stadium_draw_visible_sections_25610
    constexpr uint32_t kDrawLayout2 = 0x0C0FB028;          // stadium_draw_stand_sections
    constexpr uint32_t kDrawLayout3 = 0x0C0FB88C;          // stadium_draw_section_row
    constexpr uint32_t kDrawOtherLayouts = 0x0C0FBBAE;     // stadium_draw_kind_sections
    constexpr uint32_t kDrawExtra = 0x0C0FD060;            // the extra pass of display mode 2
    constexpr uint32_t kCounterGate = 0x0C2D8198 + 280;    // u16
    constexpr uint32_t kCtxClock = 52, kClockPhase = 16, kClockTicks = 32;
    constexpr uint32_t kCtxDisplay = 36, kDisplayMode = 2;
    constexpr int16_t kPhaseOpening = 25;
    constexpr int32_t kOpeningTicks = 181;
    constexpr uint8_t kDisplayModeExtra = 2;

    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    const bool opening =
        load<int16_t>(clock + kClockPhase) == kPhaseOpening && !(load<int32_t>(clock + kClockTicks) >= kOpeningTicks);
    if (!opening && (load<uint16_t>(kCounterGate) & 0xFE) == 0) {
        store<uint32_t>(stadium + 20, load<uint32_t>(stadium + 20) + 1);
        store<uint32_t>(stadium + 24, load<uint32_t>(stadium + 24) + 1);
    }

    math::require_single_moves("stadium frame_update with FPSCR.SZ=1");
    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    {
        GuestFrame frame(8);    // saved r13 and pr
        call_game(kUploadPalettes, stadium);
        switch (load<uint8_t>(stadium)) {
            case 1: call_game(kDrawLayout1, stadium); break;
            case 3: call_game(kDrawLayout3, stadium); break;
            case 0: call_game(kDrawLayout0, stadium); break;
            case 2: call_game(kDrawLayout2, stadium); break;
            default: call_game(kDrawOtherLayouts, stadium); break;
        }
    }
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxDisplay) + kDisplayMode) == kDisplayModeExtra)
        tail_call_game(kDrawExtra, stadium);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FD46C, stadium_frame_update, game::stadium::frame_update)
