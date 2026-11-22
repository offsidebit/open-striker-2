// View of a player record in game memory.
//
// Field names are descriptive where the game's use is clear and neutral (`word_0x34`, ...) where it is not.
// Every offset below was read off the original code; the function that established it is noted in brackets.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::player {

class Player : public GuestRecord {
public:
    using GuestRecord::GuestRecord;

    // Offsets that are used directly by address arithmetic (e.g. indexed tables).
    static constexpr uint32_t kBandThresholds = 0x2C0;   // three increasing floats [distance_band]
    static constexpr uint32_t kModeBeyond = 0x3C;        // mode byte used when the distance is beyond a threshold
    static constexpr uint32_t kModeWithin = 0x3D;        // mode byte used when the distance is within it
    static constexpr uint32_t kInnerExtent = 0x48;       // float extent, scaled by 17.5 [extent_band]
    static constexpr uint32_t kOuterExtent = 0x4C;       // float extent, scaled by 17.5 [extent_band]
    static constexpr uint32_t kStoredPositionA = 0x2E8;  // x, z floats [distance_to_point, selector 3]
    static constexpr uint32_t kStoredPositionB = 0x2F0;  // x, z floats [distance_to_point, other selectors]
    static constexpr uint32_t kTeamPointer = 0xD00;      // word: address of the record this player points to

    // +0x00: address of the player's descriptor record; its byte at +0x13 is a type code (4 is special) [0C062890].
    uint32_t descriptor() const { return load<uint32_t>(at(0x00)); }
    // +0x1C, +0x20, +0x24: a 3-float vector, written by vec3_set / vec3_copy [0C065812, 0C065820].
    uint32_t vector_0x1c() const { return at(0x1C); }
    // +0x28 (byte): cleared by the motion reset [0C063688].
    void clearByte_0x28() const { store<uint8_t>(at(0x28), 0); }
    // +0x30 (byte): side flag; non-zero mirrors facing angles [0C1001FC].
    int8_t sideFlag() const { return load<int8_t>(at(0x30)); }
    // +0x34 (word): its low 16 bits are compared with the team's x threshold [0C064578].
    int32_t word_0x34() const { return load<int32_t>(at(0x34)); }
    // +0x84 (byte), +0x85 (byte), +0xCB (byte): flag bytes cleared by the motion reset [0C063688]; +0x85 is also
    // cleared by clear_flag_0x85 unless the descriptor type is 4 [0C062890]. +0xD0 (byte) gates that clear.
    // +0x44 (u16): an id; 0x2DA and 0x2E0 are special [0C068FB0].
    uint16_t id() const { return load<uint16_t>(at(0x44)); }
    // +0xD00 (word): address of a second record (the team record); many checks read bytes and floats from it.
    uint32_t team() const { return load<uint32_t>(at(kTeamPointer)); }
    // +0x4A0 and +0x4A8 (floats): a running value and its rate/limit; used together in [0C0686AE] and compared with
    // limits in [0C06811C, 0C0682A0]. Meaning not established.
    float float_0x4a0() const { return load<float>(at(0x4A0)); }
    float float_0x4a8() const { return load<float>(at(0x4A8)); }
    // Byte fields that several AI predicates test; meanings not established.
    uint8_t byte_0x53() const { return load<uint8_t>(at(0x53)); }    // flag bits 0x80, 0xA0 tested [0C06FBD4]
    uint8_t byte_0x75() const { return load<uint8_t>(at(0x75)); }    // 0, 1 or larger [0C061600, 0C07061E]
    uint8_t byte_0x89() const { return load<uint8_t>(at(0x89)); }    // 13 and 15 are special [0C0674FC]
    uint8_t byte_0x8a() const { return load<uint8_t>(at(0x8A)); }    // 24 and 26 are special [0C07061E]
    uint8_t byte_0xc7() const { return load<uint8_t>(at(0xC7)); }    // 74..76, 113, 114 are special [0C05BC54]
};

// Addresses of game functions and tables that several player rewrites use.
namespace refs {
constexpr uint32_t kEnterState = 0x0C07030E;      // player_enter_state(player, record, value, code)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;       // rand_float_abs()
constexpr uint32_t kRangeFlag = 0x0C067F9C;       // ai_type_range_flag(object, ...): non-zero when in range
constexpr uint32_t kScanZone = 0x0C05C622;        // ai_scan_players_in_zone(object, object, record, fr4, fr5)
constexpr uint32_t kPairGetField = 0x0C07A8E8;    // obj_pair_get_field(table, key, mask)
constexpr uint32_t kEntryLookup = 0x0C0ED754;     // snd_object_update(a, b): returns an entry whose u16 at +4 is a time
constexpr uint32_t kPairTable = 0x0C1929E0;       // 8-byte rows {first, second} of player slot indices
constexpr uint32_t kSlotMaskTable = 0x0C1939F8;   // one word per slot index
constexpr uint32_t kSlotArray = 0x780;            // offset in a player: 64-byte slot records
constexpr uint32_t kSlotStride = 0x40;
}  // namespace refs

}  // namespace vs2::game::player
