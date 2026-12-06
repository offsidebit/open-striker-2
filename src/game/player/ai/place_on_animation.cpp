// Placing a player from the move it plays, for a few animations, once the player's reach has grown past the
// animation's threshold (called from ai_state_code_step).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlaceFromEntity = 0x0C06B488;   // player_place_from_entity(move, player, code, flags, x, y)
constexpr uint32_t kMoveCode = 52;                  // word of the move: its low 16 bits are copied to the player
constexpr uint32_t kPlayerFlags = 24;               // word
constexpr uint32_t kPlayerMoveCode = 44;            // word
constexpr uint32_t kPlayerAnimation = 68;           // s16
constexpr uint32_t kPlayerReach = 1184;             // float
constexpr uint32_t kPlacementCode = 485;

}  // namespace

// match_place_player_from_entity @0C070AA8: for animations 71/72, 73, 75 and 76, unless the player's reach is below
// 27, 21, 23 or 25, copies the move's code to the player and places it from the move (flags = (player flags | 4) ^
// 2; the first two floats 6 and 1 for animations 71/72, 1 and 1 otherwise). Returns 1 for those animations, 0 for any
// other.
int32_t place_on_animation(uint32_t move, uint32_t player) {
    GuestFrame frame(16);   // saved r12, r13, fr15 and pr
    const int32_t animation = load<int16_t>(player + kPlayerAnimation);
    const uint32_t flags = (load<uint32_t>(player + kPlayerFlags) | 4) ^ 2;
    float threshold, first = 1.0f;
    switch (animation) {
        case 71:
        case 72: threshold = 27.0f; first = 6.0f; break;
        case 73: threshold = 21.0f; break;
        case 75: threshold = 23.0f; break;
        case 76: threshold = 25.0f; break;
        default: return 0;
    }
    if (!(threshold > load<float>(player + kPlayerReach))) {
        store<uint32_t>(player + kPlayerMoveCode, load<uint32_t>(move + kMoveCode) & 0xFFFF);
        call_game(kPlaceFromEntity, move, player, kPlacementCode, flags, first, 1.0f);
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C070AA8, match_place_player_from_entity, game::player::place_on_animation)
