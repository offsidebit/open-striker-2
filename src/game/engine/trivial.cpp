// Trivial engine functions: empty placeholders, jump stubs that forward to
// another function, and single-word getters/setters on engine globals.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// Globals read or written by the one-line accessors below. Their meaning is
// not known from these accessors alone.
constexpr uint32_t kWord0C1AA84C = 0x0C1AA84C;  // read by gd_get_error_code
constexpr uint32_t kWord0C1AA850 = 0x0C1AA850;
constexpr uint32_t kWord0C1AA854 = 0x0C1AA854;
constexpr uint32_t kWord0C362304 = 0x0C362304;
constexpr uint32_t kWord0C362308 = 0x0C362308;
constexpr uint32_t kWord0C3624E0 = 0x0C3624E0;  // written by snd_set_ring_base

// Forwards the four argument registers unchanged; the stub the original jumps
// out of never touches the stack, so the target sees the caller's frame.
uint32_t forward(uint32_t target, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return call_game<uint32_t>(target, a, b, c, d);
}

}  // namespace

void do_nothing() {}

int return_one() { return 1; }

// --- jump stubs ---
uint32_t jump_to_0c033222(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C033222, a, b, c, d); }
uint32_t jump_to_0c03d8f4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03D8F4, a, b, c, d); }
uint32_t jump_to_task_yield(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C043A28, a, b, c, d); }
uint32_t jump_to_0c036f2c(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C036F2C, a, b, c, d); }
uint32_t jump_to_0c03f312(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03F312, a, b, c, d); }
uint32_t jump_to_0c03551a(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03551A, a, b, c, d); }
uint32_t jump_to_0c03d8d0(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03D8D0, a, b, c, d); }
uint32_t jump_to_0c122cc0(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C122CC0, a, b, c, d); }
uint32_t jump_to_0c021d74(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C021D74, a, b, c, d); }
uint32_t jump_to_0c032bf0(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C032BF0, a, b, c, d); }
uint32_t jump_to_0c03d904(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return forward(0x0C03D904, a, b, c, d); }
// Continues into the display-state step of the HUD (hud_display_state_step), which takes the display record in the
// first argument; a tail call, so the step returns straight to our caller.
void jump_to_hud_display_state_step(uint32_t display) { tail_call_game(0x0C093C18, display); }
// Same, but the second argument is replaced by 0 before jumping.
uint32_t jump_to_0c021dda_with_zero(uint32_t a, uint32_t, uint32_t c, uint32_t d) {
    return forward(0x0C021DDA, a, 0, c, d);
}

// --- accessors ---
uint32_t get_word_0c1aa84c() { return load<uint32_t>(kWord0C1AA84C); }
void set_word_0c1aa850(uint32_t value) { store<uint32_t>(kWord0C1AA850, value); }
uint32_t get_word_0c1aa854() { return load<uint32_t>(kWord0C1AA854); }
void set_word_0c1aa854(uint32_t value) { store<uint32_t>(kWord0C1AA854, value); }
uint32_t get_word_0c362304() { return load<uint32_t>(kWord0C362304); }
uint32_t get_word_0c362308() { return load<uint32_t>(kWord0C362308); }
void set_word_0c3624e0(uint32_t value) { store<uint32_t>(kWord0C3624E0, value); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0765C6, util_noop_0c0765c6, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C07F8E8, util_noop_0c07f8e8, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C08CE3A, util_noop_0c08ce3a, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C09A954, util_return_stub, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C0A83FA, util_noop_0c0a83fa, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116B84, util_noop_0c116b84, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116B94, util_noop_0c116b94, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116B9C, util_noop_0c116b9c, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BA4, util_noop_0c116ba4, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BA8, util_noop_0c116ba8, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BB0, util_noop_0c116bb0, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BB4, util_noop_0c116bb4, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BB8, util_noop_0c116bb8, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BBC, util_noop_0c116bbc, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BC0, util_noop_0c116bc0, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BCC, util_noop_0c116bcc, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BD4, util_noop_0c116bd4, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BE4, util_noop_0c116be4, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116BF0, util_noop_0c116bf0, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C30, util_noop_0c116c30, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C28, util_noop_0c116c28, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C40, util_noop_0c116c40, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C44, util_noop_0c116c44, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C116C5C, util_noop_0c116c5c, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C058AC0, util_noop_3, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C076558, util_noop_0c076558, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C07F8E4, util_noop_0c07f8e4, game::engine::do_nothing)
VS2_GAME_FUNCTION(0x0C05AB60, util_return_one, game::engine::return_one)

VS2_GAME_FUNCTION(0x0C022A12, thunk_to_sub_0c033222, game::engine::jump_to_0c033222)
VS2_GAME_FUNCTION(0x0C0313CE, thunk_to_sub_0c03d8f4, game::engine::jump_to_0c03d8f4)
VS2_GAME_FUNCTION(0x0C03F322, task_yield_thunk, game::engine::jump_to_task_yield)
VS2_GAME_FUNCTION(0x0C024120, vibration_unit_present_stub, game::engine::jump_to_0c036f2c)
VS2_GAME_FUNCTION(0x0C0328AA, thunk_to_sub_0c03f312, game::engine::jump_to_0c03f312)
VS2_GAME_FUNCTION(0x0C022ABC, thunk_to_sub_0c03551a, game::engine::jump_to_0c03551a)
VS2_GAME_FUNCTION(0x0C03111E, thunk_to_sub_0c03d8d0, game::engine::jump_to_0c03d8d0)
VS2_GAME_FUNCTION(0x0C0E9070, util_thunk_122cc0, game::engine::jump_to_0c122cc0)
VS2_GAME_FUNCTION(0x0C020786, thunk_to_sub_0c021d74, game::engine::jump_to_0c021d74)
VS2_GAME_FUNCTION(0x0C0229FA, thunk_to_sub_0c032bf0, game::engine::jump_to_0c032bf0)
VS2_GAME_FUNCTION(0x0C0313D4, thunk_to_sub_0c03d904, game::engine::jump_to_0c03d904)
VS2_GAME_FUNCTION(0x0C092FCC, thunk_to_sub_0c093c18, game::engine::jump_to_hud_display_state_step)
VS2_GAME_FUNCTION(0x0C021538, thunk_to_sub_0c021dda_r5_0, game::engine::jump_to_0c021dda_with_zero)

VS2_GAME_FUNCTION(0x0C1224DE, gd_get_error_code, game::engine::get_word_0c1aa84c)
VS2_GAME_FUNCTION(0x0C1230E6, engine_word_0c1aa850_set, game::engine::set_word_0c1aa850)
VS2_GAME_FUNCTION(0x0C1230DA, engine_word_0c1aa854_get, game::engine::get_word_0c1aa854)
VS2_GAME_FUNCTION(0x0C1230E0, engine_word_0c1aa854_set, game::engine::set_word_0c1aa854)
VS2_GAME_FUNCTION(0x0C122514, engine_word_0c362304_get, game::engine::get_word_0c362304)
VS2_GAME_FUNCTION(0x0C12251A, engine_word_0c362308_get, game::engine::get_word_0c362308)
VS2_GAME_FUNCTION(0x0C125202, snd_set_ring_base, game::engine::set_word_0c3624e0)
