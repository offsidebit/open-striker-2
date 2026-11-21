// Initialising the display block embedded in the current object (its HUD number field).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kObjectDisplayBlock = 19548;  // offset of the embedded display block
constexpr uint32_t kObjectDisplayPointer = 36;   // object word: address of its display block
constexpr uint32_t kBlockLayer = 168;            // display block: layer record, its first word the value shown

constexpr uint32_t kSetupLayer = 0x0C10CED4;     // (layer record)
constexpr uint32_t kClearFields = 0x0C093476;    // hud_clear_fields(block)
constexpr uint32_t kFormatNumber = 0x0C09311C;   // (block, value)

}  // namespace

// Points the object's display pointer at its embedded block, clears and sets the block up, and
// formats the block's current value (tail call).
void hud_init_display_block(ContextPointer object) {
    const uint32_t block = object.address + kObjectDisplayBlock;
    store<uint32_t>(object.address + kObjectDisplayPointer, block);
    store<uint8_t>(block, 0);
    {
        GuestFrame frame(8);  // pr and one local
        // The pointer is re-read from the object before each use, as in the original.
        call_game(kSetupLayer, load<uint32_t>(object.address + kObjectDisplayPointer) + kBlockLayer);
        call_game(kClearFields, load<uint32_t>(object.address + kObjectDisplayPointer));
    }
    const uint32_t current = load<uint32_t>(object.address + kObjectDisplayPointer);
    tail_call_game(kFormatNumber, current, load<uint32_t>(current + kBlockLayer));
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C092F58, hud_init_display_block, game::engine::hud_init_display_block)
