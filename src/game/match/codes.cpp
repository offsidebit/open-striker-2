// Two mappings of motion/action codes used by the match code.
//
// The codes are the values the player motion code passes around (callers in
// player_02/player_03); what each code stands for is not established, so the
// tables below keep the raw values.
#include <cstdint>

#include "abi.h"

namespace vs2::game::match {

// map_code_to_index: the position of a motion code character in the list
// "eSR321TU}Q\]^_`", or 15 for any other code. Only the low byte counts.
int32_t code_to_index(uint8_t code) {
    constexpr uint8_t kCodes[] = {'e', 'S', 'R', '3', '2', '1', 'T', 'U', '}', 'Q', '\\', ']', '^', '_', '`'};
    constexpr int32_t kNotFound = 15;
    for (int32_t i = 0; i < kNotFound; ++i) {
        if (code == kCodes[i]) return i;
    }
    return kNotFound;
}

// action_code_shift: maps an action code to a related one by adding a fixed step
// per code group; codes outside every group give 0 (not the code itself).
// The whole 32-bit value is compared.
int32_t related_action_code(int32_t code) {
    switch (code) {
        case 71:
        case 72:
        case 73: return code + 8;
        case 75:
        case 76:
        case 101:
        case 102: return code + 7;
        case 89:
        case 90:
        case 91: return code + 3;
        case 103:
        case 118:
        case 119:
        case 120:
        case 121:
        case 128:
        case 129:
        case 130:
        case 131: return code + 4;
        case 140:
        case 316:
        case 429: return code + 1;
        case 457: return code + 2;
        case 96: return code - 1;
        case 99:
        case 100: return code - 2;
        default: return 0;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C065722, map_code_to_index, game::match::code_to_index)
VS2_GAME_FUNCTION(0x0C07096C, action_code_shift, game::match::related_action_code)
