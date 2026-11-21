// Small helpers that read the caller's context object (r14) or a fixed global: an interpolation clamp, a table
// lookup and the turn-target setter. Field meanings are not established; offsets are written out.
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

float game_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

}  // namespace

// Value `scale` (0.3) of the way from the world's word +4 to the record's word +144, truncated, added to the
// world's word +4; 0 when the result is above the world's word +8 or below its word +4.
int32_t interpolate_to_limit(uint32_t record, ContextPointer context) {
    constexpr uint32_t kTarget = 144;
    const uint32_t world = load<uint32_t>(context.address + 4);
    const int32_t base = load<int32_t>(world + 4);
    const int32_t limit = load<int32_t>(world + 8);
    const int32_t difference = static_cast<int32_t>(load<uint32_t>(record + kTarget) - static_cast<uint32_t>(base));
    const float scaled = static_cast<float>(difference) * game_float(0x3E999999);
    const int32_t result = static_cast<int32_t>(static_cast<uint32_t>(base) + op_ftrc(scaled));
    if (result > limit) return 0;
    if (result >= base) return result;
    return 0;
}

// Reads a signed byte (+3 for mode 0, +4 for mode 1) from the 16-byte-by-4-byte table row at 0x0C12C604 selected by
// `row` and `column`; modes 3 and 4 return 3 when the player's profile float +148 exceeds 20.0, else 1; any other mode
// returns 1.
int32_t table_row_value(uint32_t record, uint32_t row, uint32_t column, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kTable = 0x0C12C604;
    constexpr uint32_t kProfile = 3328;
    constexpr uint32_t kPlayerArray = 196;
    const uint32_t player = load<uint32_t>(context.address + kPlayerArray +
                                           static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + 2))) * 4);
    const uint32_t profile = load<uint32_t>(player + kProfile);
    const uint32_t entry = load<uint32_t>(kTable + (row & 0xFF) * 16 + (column & 0xFF) * 4);
    switch (mode & 0xFF) {
        case 0:
            return load<int8_t>(entry + 3);
        case 1:
            return load<int8_t>(entry + 4);
        case 3:
        case 4:
            return load<float>(profile + 148) > game_float(0x41A00000) ? 3 : 1;
        default:
            return 1;
    }
}

// Records the turn request: copies the word at +160 to +172, clears +168, mirrors it into the shared record the global
// pointer 0x0C2E4970 holds (word +8 = 0, word +12 = the copied value) and stores the two signed 16-bit values
// `first` and `second`, scaled by 2*pi/65536 (9.587e-5), as floats at +16 and +20 of that shared record.
void set_turn_request(uint32_t record, int32_t second, int32_t first) {
    constexpr uint32_t kSharedPointer = 0x0C2E4970;
    const float radians_per_unit = game_float(0x38C90FDA);
    const auto signed_half = [](int32_t value) {
        // Mirrors the original's "negate, keep 16 bits, negate" for negative values.
        if (value >= 0) return static_cast<int32_t>(static_cast<uint32_t>(value) & 0xFFFF);
        const uint32_t magnitude = (0u - static_cast<uint32_t>(value)) & 0xFFFF;
        return static_cast<int32_t>(0u - magnitude);
    };
    const uint32_t previous = load<uint32_t>(record + 160);
    store<uint32_t>(record + 172, previous);
    store<uint32_t>(record + 168, 0);
    store<uint32_t>(load<uint32_t>(kSharedPointer) + 8, 0);
    const uint32_t copied = load<uint32_t>(record + 172);
    store<uint32_t>(load<uint32_t>(kSharedPointer) + 12, copied);
    store<float>(load<uint32_t>(kSharedPointer) + 16, static_cast<float>(signed_half(first)) * radians_per_unit);
    store<float>(load<uint32_t>(kSharedPointer) + 20, static_cast<float>(signed_half(second)) * radians_per_unit);
}

// 1 when the player's profile has bit 4 of its flags word (+180) and the heading the player's slot selects (by the
// sign of the player's float +1144) lies within 8191 units of the profile's heading half-word (+96); else 0.
int32_t heading_within_window(uint32_t player, ContextPointer context) {
    constexpr uint32_t kProfile = 3328;
    constexpr uint32_t kWindow = 8191;
    const uint32_t profile = load<uint32_t>(player + kProfile);
    if ((load<uint32_t>(profile + 180) & 0x10) == 0) return 0;
    const uint32_t slot = load<uint32_t>(context.address + 76 +
                                         static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 14))) * 4);
    const int32_t selector = load<float>(player + 1144) > 0.0f ? load<int8_t>(slot + 58) : load<int8_t>(slot + 59);
    const uint32_t heading = load<uint32_t>(slot + 80 + static_cast<uint32_t>(selector) * 4) + 32768u;
    const uint32_t profile_heading = static_cast<uint32_t>(load<int16_t>(profile + 96));
    const int32_t difference = static_cast<int16_t>((heading & 0xFFFF) - profile_heading);
    const uint32_t magnitude = (difference >= 0 ? difference : -difference) & 0xFFFF;
    return magnitude > kWindow ? 0 : 1;
}

// Finds the first 60-byte row of the table the player's entry points to (count from the entry's +12 table, rows from
// its +4 table, both indexed by `index`) whose half-word +4 is at least the player's float +1184. Stores that row's
// byte +3 in *kind_out and half-word +4 in *limit_out; with no match *kind_out stays 1 and *limit_out is the entry's
// float +96 truncated.
void find_table_row(uint32_t player, uint32_t index, uint32_t kind_out, uint32_t limit_out, ContextPointer context) {
    constexpr uint32_t kEntryTable = 56;
    constexpr uint32_t kRowStride = 60;
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + kEntryTable) +
                                          static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + 68))) * 4);
    const uint32_t offset = index * 4;
    uint32_t row = load<uint32_t>(load<uint32_t>(entry + 4) + offset);
    const int32_t count = load<int32_t>(load<uint32_t>(entry + 12) + offset);
    store<uint32_t>(kind_out, 1);
    store<uint32_t>(limit_out, op_ftrc(load<float>(entry + 96)));
    for (int32_t i = 0; i < count; ++i, row += kRowStride) {
        const float limit = static_cast<float>(load<uint16_t>(row + 4));
        if (load<float>(player + 1184) > limit) continue;
        store<uint32_t>(kind_out, load<uint8_t>(row + 3));
        store<uint32_t>(limit_out, load<uint16_t>(row + 4));
        return;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09EAE4, ai_interpolate_to_limit, game::player::interpolate_to_limit)
VS2_GAME_FUNCTION(0x0C07E2AA, ai_table_row_value, game::player::table_row_value)
VS2_GAME_FUNCTION(0x0C0793E0, ai_set_turn_request, game::player::set_turn_request)
VS2_GAME_FUNCTION(0x0C0AE794, ai_heading_within_window, game::player::heading_within_window)
VS2_GAME_FUNCTION(0x0C0A49DA, ai_find_table_row, game::player::find_table_row)
