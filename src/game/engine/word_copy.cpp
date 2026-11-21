// A counted word copy (the compiler's own block-copy helper, mem_copy_words_unrolled, stays generated: see
// copy_words_unrolled in libc/runtime.h for rewrites that call it).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kWordBytes = 4;

}  // namespace

// util_copy_words_n: copies `bytes` / 4 words (the game's float-based division) from `source` to `destination`,
// lowest first. Returns the word count.
int32_t copy_counted_words(uint32_t source, uint32_t destination, int32_t bytes) {
    const int32_t words = game_div(bytes, static_cast<int32_t>(kWordBytes));
    for (int32_t left = words; left > 0; --left) {
        store<uint32_t>(destination, load<uint32_t>(source));
        source += kWordBytes;
        destination += kWordBytes;
    }
    return words;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F420, util_copy_words_n, game::engine::copy_counted_words)
