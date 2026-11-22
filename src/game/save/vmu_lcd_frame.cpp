// Showing a 48-byte image on a memory card's LCD.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotCombinedByte = 0x0C023F50;  // io_slot_combined_byte(port) -> orientation code
constexpr uint32_t kLcdBlit = 0x0C023FBC;           // vmu_lcd_blit(port, image, mode)
constexpr uint32_t kModeFlipped = 3;

}  // namespace

// vmu_lcd_show_frame @0C10CBFA: the port's orientation code picks the blit mode: 3 for code 1, 0 for codes 0, 2
// and 3. For any other code the original passes on whatever io_slot_combined_byte left in the mode register, so the
// rewrite does the same. Returns what the blit leaves in the result register.
uint32_t lcd_show_frame(uint32_t image, uint32_t portArgument) {
    GuestFrame frame(16);   // pr and three local words: image, port, port byte
    const uint32_t port = static_cast<uint8_t>(portArgument);
    store<uint32_t>(frame[0], image);
    store<uint8_t>(frame[8], static_cast<uint8_t>(port));
    store<uint32_t>(frame[4], port);
    const uint32_t code = call_game<uint32_t>(kSlotCombinedByte, port);
    uint32_t mode = g_cpu.r[6];   // the callee's leftover, used for codes other than 0..3
    if (code == 0 || code == 2 || code == 3)
        mode = 0;
    else if (code == 1)
        mode = kModeFlipped;
    return call_game<uint32_t>(kLcdBlit, load<uint32_t>(frame[4]), load<uint32_t>(frame[0]), mode);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C10CBFA, vmu_lcd_show_frame, game::save::lcd_show_frame)
