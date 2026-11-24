// The GD file system's directories: changing the current directory by path and opening a directory entry as a file
// request. The file system context (the word 0C18A4F8 points at it) holds the handle count at +0, the first word
// pair of the path table's arguments at +4 and +8, the current directory table at +16, the handle table at +24 and
// the directory-load state at +64.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kContextPointer = 0x0C18A4F8;     // word: the file system context
constexpr uint32_t kPathTablePointer = 0x0C1AA910;   // word: the path table's current record
constexpr uint32_t kFindDirEntry = 0x0C0305F2;       // file_find_dir_entry(name, directory, 0) -> 1-based entry or 0
constexpr uint32_t kPathTableLookup = 0x0C030662;    // file_path_table_lookup(state, a, b, path) -> directory sector
constexpr uint32_t kPathTableLoadEntry = 0x0C030762; // file_path_table_load_entry(state, a, b, path; record)
constexpr uint32_t kLoadDirectory = 0x0C030522;      // file_load_directory(state, sector, table, size) -> 0 / error
constexpr uint32_t kCopyWord = 0x0C020452;           // gdfs_copy_word_16_to_60_when_first_word_ge_2(table)
constexpr uint32_t kSetErrorWord = 0x0C02015C;       // engine_set_context_word_30(code)
constexpr uint32_t kRequestInit = 0x0C020BBE;        // file_req_init(request, entry number, sector, size)

constexpr uint32_t kContextCount = 0, kContextPathA = 4, kContextPathB = 8, kContextDirectory = 16, kContextHandles = 24,
                   kContextLoadState = 64, kLoadStateFromPath = 128;
constexpr uint32_t kDirectoryEntries = 16, kEntryBytes = 44, kEntryFlags = 8, kEntrySector = 0, kEntrySize = 4;
constexpr uint8_t kEntryIsDirectory = 2;
constexpr uint32_t kSectorOffset = 150;              // the disc's first 150 sectors precede the data
constexpr uint32_t kRootDirectoryBytes = 2048;
constexpr uint32_t kHandleBytes = 84, kHandleInUse = 76;
constexpr int32_t kErrorNotFound = -8, kErrorNoHandle = -9, kErrorNotDirectory = -11, kErrorTableFull = -12;
constexpr uint16_t kPathTableMode = 1;

}  // namespace

// gdfs_change_directory_by_path @0C0209F6: loads the directory named by `path` into the directory table `table`
// (the current one when 0). A path starting with '/' or '\\' is looked up in the path table (from its record when
// the table is in the mode that loads entries), anything else by name in the current directory; the directory entry
// must have the directory flag. Returns the load's result, -8 when the name is unknown or -11 when it is not a
// directory. When the path table's record is for the loaded sector and the load went through (or the table
// overflowed, -12) the table's word +16 is copied to +60.
int32_t gdfs_change_directory_by_path(uint32_t path, uint32_t table) {
    GuestFrame frame(32);   // r9..r14, pr and macl
    const SavedMacl macl;
    const uint32_t context = load<uint32_t>(kContextPointer);
    if (table == 0) table = load<uint32_t>(context + kContextDirectory);
    const uint32_t record = load<uint32_t>(kPathTablePointer);
    const int8_t first = load<int8_t>(path);
    uint32_t sector, size;
    if (first == '/' || first == '\\') {
        uint32_t found;
        if (load<int16_t>(record) == kPathTableMode) {
            const PushedWords recordWord{record + 8};
            found = call_game<uint32_t>(kPathTableLoadEntry, context + kLoadStateFromPath,
                                        load<uint32_t>(context + kContextPathA), load<uint32_t>(context + kContextPathB),
                                        path);
        } else {
            found = call_game<uint32_t>(kPathTableLookup, context + kLoadStateFromPath,
                                        load<uint32_t>(context + kContextPathA), load<uint32_t>(context + kContextPathB),
                                        path);
        }
        if (found == 0) return kErrorNotFound;
        size = kRootDirectoryBytes;
        sector = kSectorOffset + found;
    } else {
        const uint32_t number = call_game<uint32_t>(kFindDirEntry, path, load<uint32_t>(context + kContextDirectory), 0u);
        if (number == 0) return kErrorNotFound;
        const uint32_t entry =
            load<uint32_t>(load<uint32_t>(kContextPointer) + kContextDirectory) + kDirectoryEntries + (number - 1) * kEntryBytes;
        if ((load<uint8_t>(entry + kEntryFlags) & kEntryIsDirectory) == 0) return kErrorNotDirectory;
        sector = load<uint32_t>(entry + kEntrySector) + kSectorOffset;
        size = load<uint32_t>(entry + kEntrySize);
    }
    const int32_t result = call_game<int32_t>(kLoadDirectory, load<uint32_t>(kContextPointer) + kContextLoadState, sector,
                                              table, size);
    const uint32_t current = load<uint32_t>(kPathTablePointer);
    if (load<int16_t>(current) == kPathTableMode && load<uint32_t>(current + 4) == sector &&
        (result == 0 || result == kErrorTableFull)) {
        call_game(kCopyWord, table);
    }
    return result;
}

// gdfs_open_dir_entry_for_request @0C020C2C: finds the directory entry `name` (in `table`, or the current directory
// when 0) and starts a file request for it in the first free handle of the handle table (handle +76 is the in-use
// word): the request is initialised with the entry number, its sector (+150) and its size. Returns the handle, or
// 0 after recording the error -8 (no such entry) or -9 (no free handle) in the context.
uint32_t gdfs_open_dir_entry_for_request(uint32_t name, uint32_t table) {
    GuestFrame frame(20);   // r12..r14, pr and macl
    const SavedMacl macl;
    if (table == 0) table = load<uint32_t>(load<uint32_t>(kContextPointer) + kContextDirectory);
    const uint32_t number = call_game<uint32_t>(kFindDirEntry, name, table, 0u);
    if (number == 0) {
        call_game(kSetErrorWord, static_cast<uint32_t>(kErrorNotFound));
        return 0;
    }
    const uint32_t offset = kEntryBytes * (number - 1);
    const uint32_t context = load<uint32_t>(kContextPointer);
    uint32_t handle = load<uint32_t>(context + kContextHandles);
    for (int32_t index = 0; index < load<int32_t>(context + kContextCount);) {
        loop_back_edge(0x0C020C6E);
        if (load<int16_t>(handle + kHandleInUse) == 0) {
            const uint32_t entry = table + kDirectoryEntries + offset;
            call_game(kRequestInit, handle, number, load<uint32_t>(entry + kEntrySector) + kSectorOffset,
                      load<uint32_t>(entry + kEntrySize));
            call_game(kSetErrorWord, 0u);
            return handle;
        }
        handle += kHandleBytes;
        ++index;
    }
    call_game(kSetErrorWord, static_cast<uint32_t>(kErrorNoHandle));
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C0209F6, gdfs_change_directory_by_path, game::sdk::gdfs_change_directory_by_path)
VS2_GAME_FUNCTION(0x0C020C2C, gdfs_open_dir_entry_for_request, game::sdk::gdfs_open_dir_entry_for_request)
