// Zone-cell pair for a player's offset point: writes two bytes to `out`. The entry record the player's side points to
// (the context's table at +84, indexed by the player's signed byte at +14) gives the entry point (+160 / +168). The
// point checked is the player's own position when the entry's byte +34 is set, else the player's position moved 0.6
// along the entry's heading. out[1] is 1 when the entry's byte +16 is set. out[0] is the map cell value at the
// angle from that point to the entry point (minus the player's base angle, +44) - or at 0 when the point lies within
// 0.36 (squared) of the entry point - and is then folded into the classes 3..7 by the entry's other bytes. The
// context (r14) is the match context; its first word is the heading function (atan2 of dx, dz).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextEntries = 84;       // word per side: the entry record

constexpr uint32_t kPlayerSide = 14;           // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats
constexpr uint32_t kPlayerBaseAngle = 44;      // word: subtracted from the heading to the entry point

constexpr uint32_t kEntryDirect = 34;          // u8: non-zero uses the player's own position, else the offset point
constexpr uint32_t kEntryFlag = 16;            // u8
constexpr uint32_t kEntryLevel = 17;           // u8
constexpr uint32_t kEntryMark = 18;            // u8
constexpr uint32_t kEntryWord = 24;            // word
constexpr uint32_t kEntryX = 160, kEntryZ = 168;   // floats

constexpr uint32_t kOffsetFunction = 0x0C0A46E0;   // math_offset_point_by_angle(record, &x, &z, x, z, distance)
constexpr uint32_t kCellLookup = 0x0C0E16AA;       // map_cell_lookup_value(coordinate)

constexpr float kOffsetDistance = 0x1.333332p-1f;  // 0.6, one ulp below the nearest float
constexpr float kNearSquared = 0x1.70a3d4p-2f;     // 0.36: the offset point counts as at the entry point below this

// The cell values the result is classified into.
constexpr uint8_t kLow = 3, kMid = 5, kHigh = 7, kClassLow = 4, kClassHigh = 6;
constexpr uint8_t kLowLimit = 3, kHighLimit = 7;

constexpr uint32_t kFrameBytes = 16 + 12;      // saved registers and the two offset-point floats
constexpr uint32_t kPointZ = 0, kPointX = 4;

// A signed byte used as a table index, sign-extended the way the original does before scaling it.
uint32_t signed_index(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

void zone_cell_pair_offset(uint32_t player, uint32_t out, uint32_t mode, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    mode &= 0xFF;
    const uint32_t entry = load<uint32_t>(context.address + kContextEntries +
                                          4 * signed_index(load<int8_t>(player + kPlayerSide)));
    if (load<int8_t>(entry + kEntryDirect) != 0) {
        store<float>(frame[kPointX], load<float>(player + kPlayerX));
        store<float>(frame[kPointZ], load<float>(player + kPlayerZ));
    } else {
        call_game<void>(kOffsetFunction, entry, frame[kPointX], frame[kPointZ], load<float>(player + kPlayerX),
                        load<float>(player + kPlayerZ), kOffsetDistance);
    }

    // Squared distance from the entry point, summed as the original's dot product.
    g_cpu.fr.f[4] = load<float>(frame[kPointX]) - load<float>(entry + kEntryX);
    g_cpu.fr.f[5] = load<float>(frame[kPointZ]) - load<float>(entry + kEntryZ);
    g_cpu.fr.f[6] = 0.0f;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    const float squared = g_cpu.fr.f[7];

    int32_t coordinate = 0;
    if (!(kNearSquared > squared)) {
        const float dz = load<float>(entry + kEntryZ) - load<float>(frame[kPointZ]);
        const float dx = load<float>(entry + kEntryX) - load<float>(frame[kPointX]);
        const int32_t heading = context_angle(context.address, dx, dz);
        const uint32_t angle = static_cast<uint16_t>(static_cast<int16_t>(heading));
        coordinate = static_cast<int16_t>(angle - load<uint32_t>(player + kPlayerBaseAngle));
    }

    // The flag byte is stored before the lookup runs; the cell value after it.
    store<uint8_t>(out + 1, load<uint8_t>(entry + kEntryFlag) == 0 ? 0 : 1);
    const uint32_t cell = call_game<uint32_t>(kCellLookup, static_cast<uint32_t>(coordinate));
    store<uint8_t>(out, static_cast<uint8_t>(cell));

    if (mode != 0) {
        if (!(load<uint8_t>(entry + kEntryLevel) > 2)) return;
        if (load<uint8_t>(entry + kEntryMark) != 1) return;
        const uint8_t value = load<uint8_t>(out);
        if (value > kMid) {
            store<uint8_t>(out, kHigh);
        } else if (value >= kMid) {
            store<uint8_t>(out, kMid);
        } else {
            store<uint8_t>(out, kLow);
        }
        return;
    }

    if (load<uint32_t>(entry + kEntryWord) == 0) return;
    if (load<int8_t>(entry + kEntryMark) == 0 || load<uint8_t>(out) == 1) {
        store<uint8_t>(out, kMid);
        return;
    }
    if (load<uint8_t>(out) > kLowLimit) {
        if (load<uint8_t>(out) >= kHighLimit) store<uint8_t>(out, kClassHigh);
    } else {
        store<uint8_t>(out, kClassLow);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06263C, ai_zone_cell_pair_offset, game::player::zone_cell_pair_offset)
