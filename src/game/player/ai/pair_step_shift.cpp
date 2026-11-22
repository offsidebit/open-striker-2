// One step of the pair separation: the excluded pair is pushed apart part by part, every other overlapping pair
// point to point, and then the step continues with sub_0c07bb6a.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPushApartPartMidpoints = 0x0C07B3CC;  // ai_pair_push_apart_midpoints(pairs)
constexpr uint32_t kSeparateOverlapping = 0x0C07B88C;     // player_separate_overlapping(pairs)
constexpr uint32_t kPairStepContinue = 0x0C07BB6A;        // sub_0c07bb6a(): reads only the context

}  // namespace

// ai_pair_step_b_shift_separate @0C07A918. The original keeps `pairs` on the stack across the first call and hands
// the second callee the word it reads back from there.
void pair_step_shift_separate(uint32_t pairs) {
    {
        GuestFrame frame(4);   // pr
        PushedWords saved{pairs};
        call_game(kPushApartPartMidpoints, pairs);
        call_game(kSeparateOverlapping, load<uint32_t>(saved[0]));
    }
    tail_call_game(kPairStepContinue);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07A918, ai_pair_step_b_shift_separate, game::player::pair_step_shift_separate)
