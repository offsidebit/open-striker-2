// The HUD name table record (built by hud_name_entry_setup, "hud_build_name_table",
// for the players of one team). Only its reset is rewritten here; the fields
// are named by offset because their use is not established.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

class NameTable : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kPairCount = 2;
    uint32_t word(uint32_t offset) const { return at(offset); }    // u32 words at +0, +4, +8, +0x10
    uint32_t bytes14(uint32_t i) const { return at(0x14 + i); }    // two u8
    uint32_t bytes16(uint32_t i) const { return at(0x16 + i); }    // two u8
    uint32_t bytes18(uint32_t i) const { return at(0x18 + i); }    // two u8
    uint32_t bytes1C(uint32_t i) const { return at(0x1C + i); }    // two u8
    uint32_t bytes1E(uint32_t i) const { return at(0x1E + i); }    // two u8, -2 = empty
};

// A global counter reset together with the table.
constexpr uint32_t kNameTableCounter = 0x0C2855CC;

}  // namespace

// hud_clear_name_table: clears the table: four words, the global counter, and the five
// byte pairs (the last one to -2), in the original's order.
void clear_name_table(uint32_t tableAddress) {
    constexpr int8_t kEmpty = -2;
    const NameTable table(tableAddress);
    store<uint32_t>(table.word(0x00), 0);
    store<uint32_t>(table.word(0x04), 0);
    store<uint32_t>(table.word(0x08), 0);
    store<uint32_t>(table.word(0x10), 0);
    store<uint32_t>(kNameTableCounter, 0);
    for (uint32_t i = 0; i < NameTable::kPairCount; ++i) {
        store<uint8_t>(table.bytes14(i), 0);
        store<uint8_t>(table.bytes16(i), 0);
        store<uint8_t>(table.bytes18(i), 0);
        store<uint8_t>(table.bytes1C(i), 0);
        store<int8_t>(table.bytes1E(i), kEmpty);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10774E, hud_clear_name_table, game::hud::clear_name_table)
