// One step of the pair separation: the excluded pair is pushed apart part by part, every other overlapping pair
// point to point, and then the step continues with 0C07BB6A.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::player {
// ai_pair_step_b_shift_separate @0C07A918. The original keeps `pairs` on the stack across the first call and hands
// the second callee the word it reads back from there.
void pair_step_shift_separate(uint32_t pairs) {
    {
        GuestFrame frame(4);   // pr
        PushedWords saved{pairs};
        call::ai_pair_push_apart_midpoints(pairs);
        call::player_separate_overlapping(load<uint32_t>(saved[0]));
    }
    call::player_shift_position_limits.tail();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07A918, ai_pair_step_b_shift_separate, game::player::pair_step_shift_separate)
