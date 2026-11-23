// Default render states: a 36-word state record filled with fixed values, converted (pvr_pack_polygon_header) and applied.
#include <cstddef>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

struct StateWord {
    uint32_t offset, value;
};

constexpr uint32_t kControlWord = 0x03F3FFFF;
constexpr uint32_t kOneFloatBits = 0x3F800000;  // 1.0f: the eight floats from +112
constexpr uint32_t kFirstFloat = 112, kFloatCount = 8;

// The words in the order the originals store them (+64 is written twice).
constexpr StateWord kStateA[] = {
    {0, kControlWord}, {4, 0},  {8, 0},  {12, 1}, {64, 0}, {16, 0}, {20, 4},  {24, 0},  {28, 0},  {32, 1},
    {36, 0},           {40, 0}, {44, 8}, {48, 6}, {52, 0}, {56, 0}, {60, 2},  {64, 0},  {68, 0},  {72, 0},
    {76, 0},           {80, 0}, {84, 0}, {88, 0}, {92, 4}, {96, 3}, {108, 0}, {100, 0}, {104, 0},
};
constexpr StateWord kStateB[] = {
    {0, kControlWord}, {4, 0},  {8, 0},   {12, 0},  {64, 0}, {16, 0}, {20, 4},  {24, 0},  {28, 0},  {32, 1},
    {36, 0},           {40, 0}, {44, 10}, {48, 11}, {52, 0}, {56, 0}, {60, 2},  {64, 0},  {68, 0},  {72, 1},
    {76, 0},           {80, 0}, {84, 0},  {88, 0},  {92, 4}, {96, 1}, {108, 0}, {100, 0}, {104, 0},
};

template <size_t N>
void fill_and_apply(uint32_t state, const StateWord (&words)[N], uint32_t apply) {
    constexpr uint32_t kConvert = 0x0C04EA00;  // pvr_pack_polygon_header(state)
    for (const StateWord& word : words) store<uint32_t>(state + word.offset, word.value);
    for (uint32_t i = 0; i < kFloatCount; ++i) store<uint32_t>(state + kFirstFloat + 4 * i, kOneFloatBits);
    {
        GuestFrame frame(8);  // saved register and pr
        call_game(kConvert, state);
    }
    tail_call_game(apply, state);
}

}  // namespace

// Fills `state` with the first default render state and applies it through 0C04F1C0.
void gfx_state_default_to_polygon_header(uint32_t state) { fill_and_apply(state, kStateA, 0x0C04F1C0); }

// Fills `state` with the second default render state and applies it through 0C04AF66.
void gfx_state_default_to_packed_colours(uint32_t state) { fill_and_apply(state, kStateB, 0x0C04AF66); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025B20, gfx_state_default_to_polygon_header, game::gfx::gfx_state_default_to_polygon_header)
VS2_GAME_FUNCTION(0x0C025BF0, gfx_state_default_to_packed_colours, game::gfx::gfx_state_default_to_packed_colours)
