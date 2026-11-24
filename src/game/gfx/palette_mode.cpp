// The palette format: the game's mode byte and the PVR palette RAM format it maps to.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPaletteModeByte = 0x0C20E181;     // the mode last set
constexpr uint32_t kPaletteFormats = 0x0C129CD8;      // u32 Kamui palette format per mode
constexpr uint32_t kSetPaletteMode = 0x0C04AE80;      // kmSetPaletteMode(format)

}  // namespace

// Records palette mode `mode` and sets the Kamui palette format of the table entry for it. The original keeps the
// mode on the stack for a moment (a word below the caller's frame) and returns kmSetPaletteMode's result.
uint32_t pal_set_mode_from_table(uint32_t mode) {
    {
        const GuestFrame frame(4);
        store<uint32_t>(frame[0], mode);
        store<uint8_t>(kPaletteModeByte, static_cast<uint8_t>(mode));
    }
    return tail_call_game<uint32_t>(kSetPaletteMode, load<uint32_t>(kPaletteFormats + 4 * mode));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0258B0, pal_set_mode_from_table, game::gfx::pal_set_mode_from_table)
