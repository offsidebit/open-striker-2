// The per-object random number generator: next state, |value| as a float in [0, 1], and reseeding.
#include <cmath>
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kRandomMultiplier = 0x00AB0123;
constexpr float kRandomScale = 2147483648.0f;       // 2^31
constexpr uint32_t kGlobalRandomSeed = 0x0C2CB0E8;  // word: seed used by random_reseed

// Next state of the generator: multiply-add, then the two halves swapped.
uint32_t advance_random_state(uint32_t state) {
    const uint32_t next = state * kRandomMultiplier + 1;
    return (next << 16) | (next >> 16);
}

}  // namespace

// Float in [0, 1]: |state / 2^31| of the object's next random state.
float random_float_abs(ContextPointer object) {
    const RandomStateBlock block(RandomObject(object.address).state_block());
    const uint32_t state = advance_random_state(block.state());
    block.set_state(state);
    const float value = static_cast<float>(static_cast<int32_t>(state));
    return std::fabs(value / kRandomScale);
}

// Next 32-bit random state of the object (also stored back).
uint32_t random_next_state(ContextPointer object) {
    const RandomStateBlock block(RandomObject(object.address).state_block());
    const uint32_t state = advance_random_state(block.state());
    block.set_state(state);
    return state;
}

// Seeds the object's generator: advances the global seed (same multiply-add
// and half swap, but only the object's state word is written back), then runs
// the object's generator max(1, seed & 3) more times.
void random_reseed(ContextPointer object) {
    const uint32_t state = advance_random_state(load<uint32_t>(kGlobalRandomSeed));
    RandomStateBlock(RandomObject(object.address).state_block()).set_state(state);
    int32_t rounds = static_cast<int32_t>(((state & 0x300) >> 12) | (state & 3));
    do {
        random_next_state(object);
        --rounds;
    } while (rounds > 0);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10AA1C, rand_float_abs, game::engine::random_float_abs)
VS2_GAME_FUNCTION(0x0C10A9AA, rand_next16, game::engine::random_next_state)
VS2_GAME_FUNCTION(0x0C10A91C, rand_reseed_object, game::engine::random_reseed)
