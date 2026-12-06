// The goal banners: the banner frame is cleared and a text printed on it, centred on the 80-unit row like the
// time-up text (banners.cpp) - "V GOAL!" (golden goal), "G GOAL!" and the penalty shoot-out's "GOAL!".
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawBannerFrame = 0x0C0E994C;   // hud_draw_banner_frame()
constexpr uint32_t kScreenWord04 = 0x0C122514;      // gd_status_first_word_get()
constexpr uint32_t kTextPrintAt = 0x0C0E8CE8;       // text_print_at(layer, x, y, text)
constexpr uint32_t kBannerEntry = 0x0C1A7274;       // layout entry: width at +4

// (80 - width) / 2 rounded toward zero (the original's addc/shar), plus one.
uint32_t banner_column() {
    constexpr int32_t kRowWidth = 80;
    const int32_t margin = kRowWidth - static_cast<int32_t>(load<uint8_t>(kBannerEntry + 4));
    return static_cast<uint32_t>(((margin + (0 > margin ? 1 : 0)) >> 1) + 1);
}

// Clears the banner and prints `text` five rows below the screen word; the text address is kept on the stack across
// the getter call, and the print is a tail call.
void show_banner_text(uint32_t text) {
    constexpr uint32_t kTop = 5;
    uint32_t y;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kDrawBannerFrame);
        PushedWords savedText{text};
        y = call_game<uint32_t>(kScreenWord04) + kTop;
    }
    tail_call_game(kTextPrintAt, 0u, banner_column(), y, text);
}

}  // namespace

// hud_show_vgoal_text.
void show_vgoal_text() { show_banner_text(0x0C16D884); }

// hud_show_ggoal_text.
void show_ggoal_text() { show_banner_text(0x0C16D890); }

// hud_show_goal_text.
void show_goal_text() { show_banner_text(0x0C16D8D8); }

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0E9A62, hud_show_vgoal_text, game::hud::show_vgoal_text)
VS2_GAME_FUNCTION(0x0C0E9A90, hud_show_ggoal_text, game::hud::show_ggoal_text)
VS2_GAME_FUNCTION(0x0C0E9CB4, hud_show_goal_text, game::hud::show_goal_text)
