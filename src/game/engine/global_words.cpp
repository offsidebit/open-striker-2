// One-word getters and setters of engine globals (disc-drive error code, asset wait mode, status words, sound ring base).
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

}  // namespace

uint32_t get_word_0c1aa84c() { return load<uint32_t>(kWord0C1AA84C); }
void set_word_0c1aa850(uint32_t value) { store<uint32_t>(kWord0C1AA850, value); }
uint32_t get_word_0c1aa854() { return load<uint32_t>(kWord0C1AA854); }
void set_word_0c1aa854(uint32_t value) { store<uint32_t>(kWord0C1AA854, value); }
uint32_t get_word_0c362304() { return load<uint32_t>(kWord0C362304); }
uint32_t get_word_0c362308() { return load<uint32_t>(kWord0C362308); }
void set_word_0c3624e0(uint32_t value) { store<uint32_t>(kWord0C3624E0, value); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C1224DE, gd_get_error_code, game::engine::get_word_0c1aa84c)
VS2_GAME_FUNCTION(0x0C1230E6, asset_loading_anim_sprite_set, game::engine::set_word_0c1aa850)
VS2_GAME_FUNCTION(0x0C1230DA, asset_wait_mode_get, game::engine::get_word_0c1aa854)
VS2_GAME_FUNCTION(0x0C1230E0, asset_wait_mode_set, game::engine::set_word_0c1aa854)
VS2_GAME_FUNCTION(0x0C122514, gd_status_first_word_get, game::engine::get_word_0c362304)
VS2_GAME_FUNCTION(0x0C12251A, gd_status_second_word_get, game::engine::get_word_0c362308)
VS2_GAME_FUNCTION(0x0C125202, snd_set_ring_base, game::engine::set_word_0c3624e0)
