// Replacement of an action word by a preset chosen from its object index. Two families of consecutive object
// indices are moved to the matching entry of a table of preset action words: 35..41 to the words of objects
// 370..376 (any other index, 33 included, to the word of object 369), and 383..386 to the words of objects 388..391
// (any other index, 382 included, to the word of object 387). The whole 16-bit word is replaced - index, mode and
// side - by a plain copy. Called from ai_pipeline_resolve_action_word: the low family when the record it examines has kind 23 (byte
// +17), the high family when that record's first word lies in 382..386.
#include "abi.h"
#include "guest.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

// Preset action words: the first is the fallback, entry k the replacement for the k-th index of the family.
constexpr uint32_t kLowPresets = 0x0C12BAB2;  // objects 369 (fallback), 370..376
constexpr uint32_t kHighPresets = 0x0C12BAC4;  // objects 387 (fallback), 388..391

constexpr uint32_t kLowFirst = 35, kLowLast = 41;
constexpr uint32_t kHighFirst = 383, kHighLast = 386;

// The preset for `index` from a family starting at `first`: entry index - first + 1, or the fallback entry 0.
uint32_t preset_word(uint32_t presets, uint32_t index, uint32_t first, uint32_t last) {
    const uint32_t entry = index >= first && index <= last ? index - first + 1 : 0;
    return presets + 2 * entry;
}

void replace_action_word(uint32_t action, uint32_t preset) { store<uint16_t>(action, load<uint16_t>(preset)); }

}  // namespace

// ai_apply_low_index_preset: the low family (indices 35..41).
void apply_low_index_preset(uint32_t action) {
    replace_action_word(action, preset_word(kLowPresets, action_index(action), kLowFirst, kLowLast));
}

// ai_apply_high_index_preset: the high family (indices 383..386).
void apply_high_index_preset(uint32_t action) {
    replace_action_word(action, preset_word(kHighPresets, action_index(action), kHighFirst, kHighLast));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0628AE, ai_apply_low_index_preset, game::player::apply_low_index_preset)
VS2_GAME_FUNCTION(0x0C062940, ai_apply_high_index_preset, game::player::apply_high_index_preset)
