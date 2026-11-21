// Lookups in the pitch grid table at 0C19458C.
//
// The table divides one 16-bit coordinate axis into cells of 8192 units,
// starting at -0x9000 (cell 0 covers -0x9000..-0x7001). Each 8-byte entry holds
// a value for the cell and the coordinate at which the cell starts.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kGridTable = 0x0C19458C;
constexpr uint32_t kGridOrigin = 0x9000;    // added before dividing into cells
constexpr uint32_t kCellShift = 13;         // 8192 units per cell
constexpr uint32_t kEntrySize = 8;

// The entry for `coordinate`. The division is a logical shift of the 32-bit
// sum, as in the original (a coordinate below -0x9000 gives a huge cell).
uint32_t grid_entry(int16_t coordinate) {
    const uint32_t cell = (static_cast<uint32_t>(static_cast<int32_t>(coordinate)) + kGridOrigin) >> kCellShift;
    return kGridTable + cell * kEntrySize;
}

}  // namespace

// map_cell_lookup_pair: stores the low byte of the cell value in `outValue`
// and the coordinate relative to the start of its cell in `outOffset`.
void cell_lookup_pair(int16_t coordinate, uint32_t outValue, uint32_t outOffset) {
    const uint32_t entry = grid_entry(coordinate);
    store<uint8_t>(outValue, static_cast<uint8_t>(load<uint32_t>(entry)));
    const uint32_t cellStart = load<uint32_t>(entry + 4);    // read after the store, like the original
    store<uint32_t>(outOffset, static_cast<uint32_t>(static_cast<int32_t>(coordinate)) - cellStart);
}

// map_cell_lookup_value: the cell value at `coordinate`.
uint32_t cell_lookup_value(int16_t coordinate) { return load<uint32_t>(grid_entry(coordinate)); }

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0E1684, map_cell_lookup_pair, game::match::cell_lookup_pair)
VS2_GAME_FUNCTION(0x0C0E16AA, map_cell_lookup_value, game::match::cell_lookup_value)
