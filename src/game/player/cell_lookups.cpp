// Map-cell lookups relative to the origin of a record (tail calls into the lookup routines).
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "match/functions.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCellOrigin = 0x2C;  // word in the record: the origin the 16-bit cell coordinate is taken from

// The coordinate relative to the record's origin, truncated to 16 bits and sign-extended, as the cell lookups take it.
int32_t relative_coordinate(uint32_t record, uint32_t coordinate) {
    return static_cast<int16_t>(coordinate - load<uint32_t>(record + kCellOrigin));
}

}  // namespace

// map_cell_lookup_value at `coordinate` relative to the record's origin (+0x2C). A tail jump in the original.
int32_t player_zone_value_rel(uint32_t record, uint32_t coordinate) {
    return static_cast<int32_t>(call::map_cell_lookup_value.tail(relative_coordinate(record, coordinate)));
}

// map_cell_lookup_pair at `coordinate` relative to the record's origin, writing through the two pointers. A tail
// jump in the original.
void player_zone_pair_rel(uint32_t record, uint32_t coordinate, uint32_t outA, uint32_t outB) {
    call::map_cell_lookup_pair.tail(relative_coordinate(record, coordinate), guest_ref<uint8_t>(outA), guest_ref<uint32_t>(outB));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E6E88, player_zone_value_rel, game::player::player_zone_value_rel)
VS2_GAME_FUNCTION(0x0C0E6E9E, player_zone_pair_rel, game::player::player_zone_pair_rel)
