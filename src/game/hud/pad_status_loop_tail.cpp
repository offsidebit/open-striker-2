// The loop tail of the options rows drawing (hud_options_rows_draw, 0C10E144): a piece of that function's body,
// entered by a jump with its 76-byte frame still open. It compares the row counter with the row count of the
// current page and either jumps back into the row body (hud_draw_pad_status) or ends the parent function.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kPageRowCounts = 0x0C1A027C;   // byte per page: rows on it
constexpr uint32_t kRowBody = 0x0C10E17E;         // hud_draw_pad_status
constexpr uint32_t kRowCounter = 48;              // parent frame: the row counter word
constexpr uint32_t kPage = 30;                    // parent frame: the page byte
constexpr uint32_t kParentFrame = 76;             // locals below the saved pr

}  // namespace

// hud_draw_pad_status_thunk: stores the row counter (r3) in the parent frame; while it is below the page's row
// count, jumps to the row body; otherwise releases the frame and returns from the parent function.
ExitsThroughPc pad_status_loop_tail(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    store<uint32_t>(r[15] + kRowCounter, r[3]);
    r[2] = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(r[15] + kPage)));
    r[0] = kPageRowCounts;
    r[3] = load<uint8_t>(r[2] + r[0]);
    r[2] = load<uint32_t>(r[15] + kRowCounter);
    cpu.t = static_cast<int32_t>(r[2]) >= static_cast<int32_t>(r[3]);
    if (!cpu.t) {
        r[3] = kRowBody;
        jump_game(kRowBody);
        return {};
    }
    r[15] += kParentFrame;
    cpu.pr = load<uint32_t>(r[15]);
    r[15] += 4;
    cpu.pc = cpu.pr;
    return {};
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10F58E, hud_draw_pad_status_thunk, game::hud::pad_status_loop_tail)
