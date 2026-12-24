// Small engine stubs: jumps through BIOS vector words, a call wrapper with fixed leading arguments, a forwarding
// thunk and an empty function.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/functions.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kVectorE0 = 0x8C0000E0;      // BIOS vector word at 8C0000E0

}  // namespace

// engine_jump_via_8c0000e0: jumps to the routine in the BIOS vector word at 8C0000E0 with its function number, 1
// (back to the BIOS menu).
uint32_t bios_vector_e0_call() { return call_game<uint32_t>(load<uint32_t>(kVectorE0), 1u); }

// engine_gd_sys_call_thunk_22eb2: calls vmu_begin_operation_7_with_name and returns its result.
int32_t vmu_begin_operation_7_thunk(uint32_t slot, uint32_t name) {
    return call::vmu_begin_operation_7_with_name(slot, name);
}

// engine_empty_return.
void empty_return() {}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C049570, engine_jump_via_8c0000e0, game::engine::bios_vector_e0_call)
VS2_GAME_FUNCTION(0x0C1222BC, engine_gd_sys_call_thunk_22eb2, game::engine::vmu_begin_operation_7_thunk)
VS2_GAME_FUNCTION(0x0C03ED28, engine_empty_return, game::engine::empty_return)
