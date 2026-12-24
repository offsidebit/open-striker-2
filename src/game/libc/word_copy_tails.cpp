// The entries of mem_copy_words_unrolled's unrolled ladder (0C02FBE6..0C02FC26): the 17 targets of its jump table
// at 0C02FC2C, indexed by the byte count 0..64. mem_copy_words_unrolled pushes r3 and jumps to the entry for its
// count, so each entry copies its words from r2 to r1 - the highest first - leaves the last word it loaded (the one
// at offset 0) in r0, and returns popping r3. The rewritten mem_copy_words_unrolled (runtime_calls.cpp) no longer
// jumps here; these keep the entries themselves, with the same private register protocol (r0/r1/r2/r3, the word
// the caller pushed), so they are register-level.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::libc {
namespace {

// Copies `words` words (the highest first) and returns through the caller's frame: r0 = the word from offset 0
// (untouched by the empty entry), r3 popped.
void copy_ladder_tail(Sh4Ctx& cpu, uint32_t words) {
    if (words != 0) cpu.r[0] = copy_words_unrolled(cpu.r[1], cpu.r[2], 4 * words);
    cpu.r[3] = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
}

void copy_16_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 16); }
void copy_15_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 15); }
void copy_14_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 14); }
void copy_13_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 13); }
void copy_12_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 12); }
void copy_11_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 11); }
void copy_10_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 10); }
void copy_9_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 9); }
void copy_8_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 8); }
void copy_7_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 7); }
void copy_6_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 6); }
void copy_5_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 5); }
void copy_4_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 4); }
void copy_3_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 3); }
void copy_2_words_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 2); }
void copy_1_word_tail(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 1); }
void return_no_copy(Sh4Ctx& cpu) { copy_ladder_tail(cpu, 0); }

}  // namespace
}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C02FBE6, engine_copy_16_words_tail, game::libc::copy_16_words_tail)
VS2_GAME_FUNCTION(0x0C02FBEA, engine_copy_15_words_tail, game::libc::copy_15_words_tail)
VS2_GAME_FUNCTION(0x0C02FBEE, engine_copy_14_words_tail, game::libc::copy_14_words_tail)
VS2_GAME_FUNCTION(0x0C02FBF2, engine_copy_13_words_tail, game::libc::copy_13_words_tail)
VS2_GAME_FUNCTION(0x0C02FBF6, engine_copy_12_words_tail, game::libc::copy_12_words_tail)
VS2_GAME_FUNCTION(0x0C02FBFA, engine_copy_11_words_tail, game::libc::copy_11_words_tail)
VS2_GAME_FUNCTION(0x0C02FBFE, engine_copy_10_words_tail, game::libc::copy_10_words_tail)
VS2_GAME_FUNCTION(0x0C02FC02, engine_copy_9_words_tail, game::libc::copy_9_words_tail)
VS2_GAME_FUNCTION(0x0C02FC06, engine_copy_8_words_tail, game::libc::copy_8_words_tail)
VS2_GAME_FUNCTION(0x0C02FC0A, engine_copy_7_words_tail, game::libc::copy_7_words_tail)
VS2_GAME_FUNCTION(0x0C02FC0E, engine_copy_6_words_tail, game::libc::copy_6_words_tail)
VS2_GAME_FUNCTION(0x0C02FC12, engine_copy_5_words_tail, game::libc::copy_5_words_tail)
VS2_GAME_FUNCTION(0x0C02FC16, engine_copy_4_words_tail, game::libc::copy_4_words_tail)
VS2_GAME_FUNCTION(0x0C02FC1A, engine_copy_3_words_tail, game::libc::copy_3_words_tail)
VS2_GAME_FUNCTION(0x0C02FC1E, engine_copy_2_words_tail, game::libc::copy_2_words_tail)
VS2_GAME_FUNCTION(0x0C02FC22, engine_copy_1_word_tail, game::libc::copy_1_word_tail)
VS2_GAME_FUNCTION(0x0C02FC26, engine_return_no_copy, game::libc::return_no_copy)
