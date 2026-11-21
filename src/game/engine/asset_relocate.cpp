// One-time relocation of the asset record table after the asset block has been loaded.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

namespace {

constexpr uint32_t kSignBit = 0x80000000u;

// Flips the sign of a float stored in guest memory (a sign-bit flip, which is what the hardware negate does).
void negate_float(uint32_t address) { store<uint32_t>(address, load<uint32_t>(address) ^ kSignBit); }

}  // namespace

// asset_relocate_table @0C10D47E: the asset block is stored with offsets relative to its start; `base` is the address
// it was loaded at. For each of the 928 records (168 bytes) this adds `base` to the stored offsets (+4, the seven
// words that offset points at, +8 and +12) and flips the sign of a fixed set of float fields; which of the three
// fields at +104..+112 are flipped depends on the record kind at +100. The meaning of the fields is not known.
// Finally the base is remembered in the loaded-block word.
void relocate_asset_table(uint32_t base) {
    constexpr uint32_t kRecordCount = 928, kRecordSize = 168;
    constexpr uint32_t kTableOffset = 4, kTableWords = 7;        // offset of a table of 7 words, each also an offset
    constexpr uint32_t kPointerA = 8, kPointerB = 12;            // two more offsets
    constexpr uint32_t kKind = 100;                              // record kind
    constexpr uint32_t kVectorX = 104, kVectorY = 108, kVectorZ = 112;
    constexpr uint32_t kFloatBlock = 32;                         // floats at +0, +8, +16, +28 and +40 from here
    constexpr uint32_t kLoadedBlockBase = 0x0C2CB0E4;

    uint32_t record = base;
    for (uint32_t i = 0; i < kRecordCount; ++i, record += kRecordSize) {
        const uint32_t table = load<uint32_t>(record + kTableOffset) + base;
        store<uint32_t>(record + kTableOffset, table);
        for (uint32_t word = 0; word < kTableWords; ++word) {
            store<uint32_t>(table + 4 * word, load<uint32_t>(table + 4 * word) + base);
        }
        store<uint32_t>(record + kPointerA, load<uint32_t>(record + kPointerA) + base);
        store<uint32_t>(record + kPointerB, load<uint32_t>(record + kPointerB) + base);

        const uint32_t kind = load<uint32_t>(record + kKind);
        if (kind == 12 || kind == 16) {
            negate_float(record + kVectorX);
        } else if (kind == 9 || kind == 13) {
            negate_float(record + kVectorX);
            negate_float(record + kVectorY);
        } else if (kind == 2) {
            negate_float(record + kVectorY);
            negate_float(record + kVectorZ);
        }
        // The fixed floats at +32, +40, +48, +60 and +72.
        negate_float(record + kFloatBlock);
        negate_float(record + kFloatBlock + 8);
        negate_float(record + kFloatBlock + 16);
        negate_float(record + kFloatBlock + 28);
        negate_float(record + kFloatBlock + 40);
    }
    store<uint32_t>(kLoadedBlockBase, base);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D47E, relocate_asset_table, game::engine::relocate_asset_table)
