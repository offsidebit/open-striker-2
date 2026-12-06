// Accessors of single words of the Maple driver's context (the block the word at 0C1C01C4 points to; see
// MapleContext in records.h). pad_operation (ports.cpp) dispatches to several of them; maple_ctx_load_10c4 is in
// maple_device_entry.cpp.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

// The word at `offset` of the current context (one load of the context pointer, then one of the word).
uint32_t context_word(uint32_t offset) { return load<uint32_t>(MapleContext::current().address() + offset); }

}  // namespace

// maple_ctx_load_0fbc @0C03DA28.
uint32_t context_word_0fbc() { return context_word(0x0FBC); }

// maple_ctx_load_10c0 @0C03D920: the high halfword of the word at 0x10C0.
uint32_t context_word_10c0_high() { return context_word(0x10C0) >> 16; }

// maple_ctx_load_10c8 @0C03D992.
uint32_t context_word_10c8() { return context_word(0x10C8); }

// maple_ctx_load_10cc @0C03D952.
uint32_t context_word_10cc() { return context_word(0x10CC); }

// maple_ctx_load_10d0 @0C03D966.
uint32_t context_word_10d0() { return context_word(0x10D0); }

// maple_ctx_load_10d8 @0C03D9A6.
uint32_t context_word_10d8() { return context_word(0x10D8); }

// maple_ctx_load_10dc @0C03D9DE.
uint32_t context_word_10dc() { return context_word(0x10DC); }

// maple_ctx_load_10e4 @0C03D9C0.
uint32_t context_word_10e4() { return context_word(0x10E4); }

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03DA28, maple_ctx_load_0fbc, game::input::context_word_0fbc)
VS2_GAME_FUNCTION(0x0C03D920, maple_ctx_load_10c0, game::input::context_word_10c0_high)
VS2_GAME_FUNCTION(0x0C03D992, maple_ctx_load_10c8, game::input::context_word_10c8)
VS2_GAME_FUNCTION(0x0C03D952, maple_ctx_load_10cc, game::input::context_word_10cc)
VS2_GAME_FUNCTION(0x0C03D966, maple_ctx_load_10d0, game::input::context_word_10d0)
VS2_GAME_FUNCTION(0x0C03D9A6, maple_ctx_load_10d8, game::input::context_word_10d8)
VS2_GAME_FUNCTION(0x0C03D9DE, maple_ctx_load_10dc, game::input::context_word_10dc)
VS2_GAME_FUNCTION(0x0C03D9C0, maple_ctx_load_10e4, game::input::context_word_10e4)
