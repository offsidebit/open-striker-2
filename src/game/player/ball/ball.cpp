// Ball action classification: the coarse classes the ball code derives from ball_compute_action_code.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFrameBytes = 4;                  // pr

// The action code for the same two arguments, as a byte.
uint8_t action_code(uint32_t first, uint32_t second) {
    const GuestFrame frame(kFrameBytes);
    return static_cast<uint8_t>(static_cast<uint32_t>(call::player_action_code_from_angle(first, second)));
}

}  // namespace

// Action classes 2 (codes 2, 6), 4 (3, 5), 3 (4), 1 (1, 7) or 0.
int32_t ball_classify_action(uint32_t first, uint32_t second) {
    switch (action_code(first, second)) {
        case 2:
        case 6: return 2;
        case 3:
        case 5: return 4;
        case 4: return 3;
        case 1:
        case 7: return 1;
        default: return 0;
    }
}

// The coarser classes 1 (codes 2, 6), 2 (3, 4, 5) or 0.
int32_t ball_classify_action_coarse(uint32_t first, uint32_t second) {
    switch (action_code(first, second)) {
        case 2:
        case 6: return 1;
        case 3:
        case 4:
        case 5: return 2;
        default: return 0;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B1D92, ball_classify_action, game::player::ball_classify_action)
VS2_GAME_FUNCTION(0x0C0B1EDE, ball_classify_action_coarse, game::player::ball_classify_action_coarse)
