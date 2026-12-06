// Two "functions" in the camera code that are data decoded as instructions: nothing calls them. They are bound
// at register level and do what the decoded instructions do - two bsrf r12 (calls relative to r12, which leave pr
// pointing into the data) with r7 stepped in their delay slots, then r12 = SR - so that the backlog of generated
// code can close; the game never runs them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::camera {
namespace {

// The decoded pair at `address` (step = the add immediate, `secondR7` = the halfword its mov.w loads).
void decoded_bsrf_pair(Sh4Ctx& cpu, uint32_t address, uint32_t step, uint32_t secondR7) {
    uint32_t* const r = cpu.r;
    const uint32_t firstReturn = address + 6, secondReturn = address + 10;
    r[7] += step;
    r[7] += step;
    jump_to_subroutine(firstReturn + r[12], firstReturn);
    r[7] = secondR7;
    jump_to_subroutine(secondReturn + r[12], secondReturn);
    r[12] = get_sr(&cpu);
}

}  // namespace

void unused_bsrf_pair(Sh4Ctx& cpu) {
    decoded_bsrf_pair(cpu, 0x0C02BC88, 32, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(0x0C02BD94))));
}

void unused_bsrf_pair_wide(Sh4Ctx& cpu) {
    decoded_bsrf_pair(cpu, 0x0C02BCF8, 34, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(0x0C02BE04))));
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C02BC88, camera_unused_code_data_bsrf_pair, game::camera::unused_bsrf_pair)
VS2_GAME_FUNCTION(0x0C02BCF8, camera_unused_code_data_bsrf_pair_wide, game::camera::unused_bsrf_pair_wide)
