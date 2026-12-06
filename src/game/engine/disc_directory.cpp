// Reading the disc's ISO9660 directory structures: loading a directory's records into the
// in-memory directory table, and resolving a directory path through the path table.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kSectorBytes = 2048;

constexpr uint32_t kReadSectors = 0x0C0203EC;   // file_read_sectors(sector, count, buffer) -> status
constexpr uint32_t kParseRecord = 0x0C03048C;   // file_parse_dir_record(record, entry) -> record length
constexpr uint32_t kCopyBytes = 0x0C030380;     // mem_copy_bytes(source, destination, count)
constexpr uint32_t kNamesEqual = 0x0C030398;    // (a, b, length) -> nonzero when the names match
constexpr uint32_t kComponentLength = 0x0C030440;  // (text, separators) -> characters before a separator
constexpr uint32_t kGetLe4 = 0x0C020114;        // gdFsGetLE4(bytes): little-endian word
constexpr uint32_t kPathSeparators = 0x0C12A568;  // "/\"

// The in-memory table of one directory's entries.
class DirectoryTable : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_count(int32_t n) const { store<int32_t>(at(0), n); }             // entries in use
    int32_t capacity() const { return load<int32_t>(at(4)); }                 // entries available
    uint32_t loaded_sector() const { return load<uint32_t>(at(8)); }          // loaded directory, 0 = none
    void set_loaded_sector(uint32_t sector) const { store<uint32_t>(at(8), sector); }
    uint32_t entries() const { return at(16); }                               // 44-byte entries
};
constexpr uint32_t kEntryBytes = 44;
constexpr uint32_t kEntrySize = 4;  // entry word: size of the file or directory in bytes

constexpr int32_t kErrorDirectoryTooLarge = -12;

// A path table record: +0 name length, +2 extent (little-endian), +6 parent number, +8 name.
constexpr uint32_t kPathRecordExtent = 2;
constexpr uint32_t kPathRecordParent = 6;
constexpr uint32_t kPathRecordName = 8;
constexpr uint32_t kRootNumber = 1;  // records are numbered from 1; record 1 is the root

uint32_t path_record_bytes(uint32_t record) {
    const uint32_t name_length = load<uint8_t>(record);
    return name_length + (name_length & 1) + kPathRecordName;  // names are padded to an even length
}

}  // namespace

// Loads the records of the directory starting at `sector` (and `size` bytes long) into `table`,
// one sector at a time through `buffer`. Does nothing when that directory is already loaded.
// Returns 0, a read error, or -12 when the table is full and the directory has more records.
int32_t file_load_directory(uint32_t buffer, uint32_t sector, uint32_t table_address, int32_t size) {
    const DirectoryTable table(table_address);
    uint32_t entry = table.entries();
    if (table.loaded_sector() == sector) return 0;
    table.set_loaded_sector(sector);

    GuestFrame frame(44);  // seven saved registers, pr and three locals
    int32_t count = 0;
    const int32_t capacity = table.capacity();
    const uint32_t buffer_end = buffer + kSectorBytes;
    uint32_t record = buffer;
    int32_t remaining = size;
    while (remaining > 0) {
        const int32_t status = call_game<int32_t>(kReadSectors, sector, 1, buffer);
        if (status != 0) {
            table.set_loaded_sector(0);
            return status;
        }
        record = buffer;
        if (count >= capacity) break;
        do {
            const uint32_t length = call_game<uint32_t>(kParseRecord, record, entry);
            if (length == 0) break;  // the rest of the sector is padding
            // The first record (".", the directory itself) carries the directory's real size.
            if (count == 0) remaining = load<int32_t>(entry + kEntrySize);
            record += length;
            entry += kEntryBytes;
            ++count;
            if (record >= buffer_end) break;
        } while (count < capacity);
        if (count >= capacity) break;
        ++sector;
        remaining -= kSectorBytes;
    }
    table.set_count(count);

    // A full table is only an error when the directory goes on after the last record read.
    if (count != capacity || remaining == 0) return 0;
    if (remaining == static_cast<int32_t>(kSectorBytes)) {
        if (record >= buffer_end || load<int8_t>(record) == 0) return 0;
    }
    table.set_loaded_sector(0);
    return kErrorDirectoryTooLarge;
}

// Resolves a directory path (`path` + 1, components separated by '/' or '\') with the path table
// of `table_size` bytes starting at `sector`, read through the 2048-byte `buffer` (which needs
// room in front of it: a record split between two sectors is moved there to make it contiguous).
// Returns the directory's first sector, or 0 when it is not found or a read fails.
uint32_t file_path_table_lookup(uint32_t buffer, uint32_t sector, int32_t table_size, uint32_t path) {
    GuestFrame frame(56);  // seven saved registers, pr and six locals
    const uint32_t parent_copy = frame[4];  // the parent number is copied out: it may be unaligned
    const uint32_t buffer_end = buffer + kSectorBytes;
    uint32_t name = path + 1;
    uint32_t number = kRootNumber;  // number of the record at `position`
    uint32_t parent = kRootNumber;  // number of the directory the next component is looked up in
    uint32_t name_length = 0;       // length of the component at `name`
    int32_t consumed = 0;
    uint32_t position = buffer_end;  // nothing read yet
    for (;;) {
        uint32_t record = position;
        if (position >= buffer_end || position + path_record_bytes(position) >= buffer_end) {
            const uint32_t unread = buffer_end - position;
            record = buffer - unread;
            call_game(kCopyBytes, position, record, unread);
            if (call_game<int32_t>(kReadSectors, sector, 1, buffer) != 0) return 0;
            ++sector;
            position = record;
        }

        call_game(kCopyBytes, record + kPathRecordParent, parent_copy, 2);
        if (load<uint16_t>(parent_copy) == parent) {
            // The root matches without a name; other records must carry the component's name.
            const bool match = number == kRootNumber ||
                               (load<uint8_t>(record) == name_length &&
                                call_game<int32_t>(kNamesEqual, record + kPathRecordName, name, name_length) != 0);
            if (match) {
                name += name_length;
                parent = number;
                if (load<int8_t>(name) == 0) return call_game<uint32_t>(kGetLe4, record + kPathRecordExtent);
                if (number != kRootNumber) ++name;  // skip the separator
                name_length = call_game<uint32_t>(kComponentLength, name, kPathSeparators);
            }
        }

        const uint32_t bytes = path_record_bytes(record);
        ++number;
        consumed += bytes;
        if (consumed >= table_size) return 0;
        position += bytes;
    }
}

// file_path_table_load_entry: file_path_table_lookup with the first component given apart - the NUL-terminated
// `first` (the fifth argument, on the stack) is matched in the root, and `path` + 1 holds the components below it.
// Returns the directory's first sector (gdFsGetLE4 of the record's extent), or 0 when it is not found or a read
// fails.
uint32_t file_path_table_lookup_from(uint32_t buffer, uint32_t sector, int32_t table_size, uint32_t path) {
    const uint32_t first = stack_argument(0);
    GuestFrame frame(72);  // seven saved registers, pr and ten locals
    const uint32_t parent_copy = frame[12];  // the parent number is copied out: it may be unaligned
    uint32_t first_length = 0;
    for (uint32_t c = first; load<int8_t>(c) != 0; ++c) ++first_length;
    const uint32_t buffer_end = buffer + kSectorBytes;
    uint32_t name = path + 1;
    bool in_first = true;           // the next match is the first component's
    uint32_t number = kRootNumber;  // number of the record at `position`
    uint32_t parent = kRootNumber;  // number of the directory the next component is looked up in
    uint32_t name_length = 0;       // length of the component at `name`
    int32_t consumed = 0;
    uint32_t position = buffer_end;  // nothing read yet
    for (;;) {
        uint32_t record = position;
        if (position >= buffer_end || position + path_record_bytes(position) >= buffer_end) {
            const uint32_t unread = buffer - position + kSectorBytes;
            record = buffer - unread;
            call_game(kCopyBytes, position, record, unread);
            if (call_game<int32_t>(kReadSectors, sector, 1, buffer) != 0) return 0;
            ++sector;
            position = record;
        }

        call_game(kCopyBytes, record + kPathRecordParent, parent_copy, 2);
        if (load<uint16_t>(parent_copy) == parent) {
            if (number == kRootNumber) {
                parent = number;  // the root matches without a name
            } else {
                const uint32_t expected = in_first ? first_length : name_length;
                const uint32_t compared = in_first ? first : name;
                if (load<uint8_t>(record) == expected &&
                    call_game<int32_t>(kNamesEqual, record + kPathRecordName, compared, expected) != 0) {
                    if (!in_first) name += name_length;
                    if (load<int8_t>(name) == 0) return call_game<uint32_t>(kGetLe4, record + kPathRecordExtent);
                    if (in_first)
                        in_first = false;
                    else if (number != kRootNumber)
                        ++name;  // skip the separator
                    name_length = call_game<uint32_t>(kComponentLength, name, kPathSeparators);
                    parent = number;
                }
            }
        }

        const uint32_t bytes = path_record_bytes(record);
        ++number;
        consumed += bytes;
        if (consumed >= table_size) return 0;
        position += bytes;
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C030522, file_load_directory, game::engine::file_load_directory)
VS2_GAME_FUNCTION(0x0C030662, file_path_table_lookup, game::engine::file_path_table_lookup)
VS2_GAME_FUNCTION(0x0C030762, file_path_table_load_entry, game::engine::file_path_table_lookup_from)
