// Player AI steps that dispatch to other checks or advance a small state counter. They read the caller's "current
// object" (r14) as a ContextPointer; its fields are named by offset only because what it is has not been established.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/ai/functions.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::player {
// Re-initialises `player` from `other` and refreshes its score. After the preparation step, a call is made with
// the player's floats at +0xD4 and +0xD8, the other's float at +0x4A4 and the player's u16 at +0xD2; then the player is
// initialised from the other (player_init_from_entity), the byte +0x76 is copied to +0xC8 and +0x56 to +0x76, the
// score function's result is stored as the float at +0xA8, and the byte +0xC5 is cleared when it equals the byte at
// +0x13 of the record at +4. What the individual values mean has not been established.
void refresh_from_entry(uint32_t player, uint32_t other) {
    const uint32_t prepared = call::ai_build_entry_flag_word(player, other);
    call::player_anim_switch(other, static_cast<uint32_t>(load<uint16_t>(player + 210)), prepared,
                    load<float>(player + 212), load<float>(player + 216), load<float>(other + 1188));
    call::player_init_from_entity(player, other);
    store<uint8_t>(player + 200, load<uint8_t>(player + 118));
    store<uint8_t>(player + 118, load<uint8_t>(player + 86));
    store<float>(player + 168, call::ai_kind_height_difference(player, other));
    if (load<int8_t>(load<uint32_t>(player + 4) + 19) == load<int8_t>(player + 197)) store<uint8_t>(player + 197, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06A990, ai_refresh_from_entry, game::player::refresh_from_entry)
