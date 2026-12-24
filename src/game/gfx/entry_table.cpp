// The 52-byte entry table at *0C18AB64 (after a leading word that points to a companion table of 32-byte entries).
// What the entries describe is not established; the names here are neutral.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Resets the entry whose index is the word at `index_pointer`: the index itself at +0, zeros everywhere else
// except the state 3 at +24, and +20 of the companion entry. The entry address is recomputed from the index and
// the table pointer before every store, as the original does (products through MACL). Returns 0.
int32_t entry_table_reset(uint32_t index_pointer) {
    constexpr uint32_t kTablePointer = 0x0C18AB64, kEntriesOffset = 4, kEntryBytes = 52;
    constexpr uint32_t kCompanionBytes = 32, kCompanionField = 20;
    constexpr uint32_t kStateOffset = 24, kInitialState = 3;
    constexpr uint32_t kClearedFields[] = {40, 44, 48, 4, 8, 12, 16, 20};
    constexpr uint32_t kClearedAfterState[] = {28, 32};
    const auto entry = [index_pointer] {
        return multiply_32(bus::load<uint32_t>(index_pointer), kEntryBytes) + bus::load<uint32_t>(kTablePointer) + kEntriesOffset;
    };
    const uint32_t index = bus::load<uint32_t>(index_pointer);
    bus::store<uint32_t>(multiply_32(kEntryBytes, index) + bus::load<uint32_t>(kTablePointer) + kEntriesOffset, index);
    for (uint32_t field : kClearedFields) bus::store<uint32_t>(entry() + field, 0);
    bus::store<uint32_t>(entry() + kStateOffset, kInitialState);
    for (uint32_t field : kClearedAfterState) bus::store<uint32_t>(entry() + field, 0);
    const uint32_t companions = bus::load<uint32_t>(bus::load<uint32_t>(kTablePointer));
    const uint32_t companion = bus::load<uint32_t>(index_pointer) * kCompanionBytes + companions;
    bus::store<uint32_t>(companion + kCompanionField, 0);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0435FC, entry_table_reset, game::gfx::entry_table_reset)
