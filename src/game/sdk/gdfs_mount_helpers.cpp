// Helpers of the GD file system's start-up (gdfs_init.cpp): the drive's transfer-end handler, the root directory
// lookup of a path record and the directory table fix-up.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kContextPointer = 0x0C18A4F8;   // word: the file system context
constexpr uint32_t kContextCurrent = 28;           // context: the request being served, 0 when idle
constexpr uint32_t kContextTable = 16;             // context: the directory table
constexpr uint32_t kRequestBuffer = 44, kRequestBytes = 48;

constexpr uint32_t kBiosCall5 = 0x0C02FD54;        // engine_bios_vector_jump_5(buffer, bytes): GD BIOS call 5
constexpr uint32_t kFindEntry = 0x0C0305F2;        // file_find_dir_entry(name, table, 0) -> 1-based index, 0 = none

// Directory table: 44-byte entries from +16 (sector word, size word, flags byte at +8).
constexpr uint32_t kTableEntries = 16, kEntryBytes = 44;
constexpr uint32_t kEntrySector = 0, kEntrySize = 4, kEntryFlags = 8;
constexpr uint32_t kSectorOffset = 150;            // logical block address -> GD-ROM sector
constexpr int32_t kNotFound = -8;

// The table fix-up: tables of version 2 and later keep the word at +16 also at +60.
constexpr uint32_t kTableVersion = 0, kTableWord = 16, kTableWordCopy = 60;
constexpr int32_t kMinimumVersion = 2;

}  // namespace

// gdfs_tail_call_with_request_buffer_and_size @0C02042A: the GD transfer interrupt handler (installed with the file
// system context as its argument). Hands the buffer and byte count of the request being served to GD BIOS call 5,
// or 0 and 0 when no request is served or it has no buffer.
uint32_t gdfs_transfer_handler(uint32_t context) {
    const uint32_t request = load<uint32_t>(context + kContextCurrent);
    uint32_t buffer = 0, bytes = 0;
    if (request != 0 && load<uint32_t>(request + kRequestBuffer) != 0) {
        bytes = load<uint32_t>(request + kRequestBytes);
        buffer = load<uint32_t>(request + kRequestBuffer);
    }
    return tail_call_game<uint32_t>(kBiosCall5, buffer, bytes);
}

// gdfs_copy_word_16_to_60_when_first_word_ge_2 @0C020452: for a directory table (non-null) whose first word is at
// least 2 (signed), copies its word +16 to +60.
void gdfs_table_fixup(uint32_t table) {
    if (table == 0) return;
    if (load<int32_t>(table + kTableVersion) >= kMinimumVersion)
        store<uint32_t>(table + kTableWordCopy, load<uint32_t>(table + kTableWord));
}

// gdfs_find_dir_entry_in_root @0C020B74: (name, out). Looks `name` up in the context's directory table; when found,
// fills `out` with the entry's sector + 150 (+0), its size (+4) and its flags byte (+8) and returns 0, else -8.
int32_t gdfs_find_in_root(uint32_t name, uint32_t out) {
    GuestFrame frame(12);   // r14, pr and MACL
    const SavedMacl savedMacl;
    const uint32_t index =
        call_game<uint32_t>(kFindEntry, name, load<uint32_t>(load<uint32_t>(kContextPointer) + kContextTable), 0u);
    if (index == 0) return kNotFound;
    const uint32_t entry = load<uint32_t>(load<uint32_t>(kContextPointer) + kContextTable) + kTableEntries +
                           multiply_32(kEntryBytes, index - 1);
    store<uint32_t>(out, load<uint32_t>(entry + kEntrySector) + kSectorOffset);
    store<uint32_t>(out + 4, load<uint32_t>(entry + kEntrySize));
    store<uint8_t>(out + 8, load<uint8_t>(entry + kEntryFlags));
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C02042A, gdfs_tail_call_with_request_buffer_and_size, game::sdk::gdfs_transfer_handler)
VS2_GAME_FUNCTION(0x0C020452, gdfs_copy_word_16_to_60_when_first_word_ge_2, game::sdk::gdfs_table_fixup)
VS2_GAME_FUNCTION(0x0C020B74, gdfs_find_dir_entry_in_root, game::sdk::gdfs_find_in_root)
