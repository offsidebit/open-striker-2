// The animation table offset of a player record's class byte.
#include "abi.h"

namespace vs2::game::player {

// player_anim_offset_by_class(record, _, owner): the base word at `owner`'s record +4, +20, plus 60 bytes per step
// of the class byte at record +199: '2' 60, '3' 120, 'R' 180, 'S' 240, 'T' 300, 'U' 360, '\' 420, '`' 480, 'e' 540,
// '}' 600; '1' and every other class add nothing. Returns the sum (the original's r0).
uint32_t anim_offset_by_class(uint32_t record, uint32_t /*unused*/, uint32_t owner) {
    constexpr uint32_t kClass = 199, kOwnerTable = 4, kBase = 20;
    uint32_t offset;
    switch (load<uint8_t>(record + kClass)) {
        case 50: offset = 60; break;
        case 51: offset = 120; break;
        case 82: offset = 180; break;
        case 83: offset = 240; break;
        case 84: offset = 300; break;
        case 85: offset = 360; break;
        case 92: offset = 420; break;
        case 96: offset = 480; break;
        case 101: offset = 540; break;
        case 125: offset = 600; break;
        default: offset = 0; break;
    }
    return load<uint32_t>(load<uint32_t>(owner + kOwnerTable) + kBase) + offset;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EE62C, player_anim_offset_by_class, game::player::anim_offset_by_class)
