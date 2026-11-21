// ISO9660-style directory handling: converting a raw directory record into the game's entry layout and
// searching the entry table by name.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCopyBytes = 0x0C030380;       // (source, destination, count)
constexpr uint32_t kNameHash = 0x0C030466;        // (name) -> 8-bit hash
constexpr uint32_t kNamesEqualExact = 0x0C0303E4; // (a, b) -> 1 when equal
constexpr uint32_t kNamesEqualFolded = 0x0C030406;// (a, b) -> 1 when equal ignoring case

// Raw directory record as stored on the disc (little-endian halves of the both-endian fields).
class RawRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t length() const { return load<uint8_t>(at(0)); }
    uint32_t extent_field() const { return at(2); }   // 4 bytes
    uint32_t size_field() const { return at(10); }    // 4 bytes
    uint8_t flags() const { return load<uint8_t>(at(25)); }
    uint32_t name_length() const { return load<uint8_t>(at(32)); }
    uint32_t name() const { return at(33); }
};

// Entry of the in-memory directory table (44 bytes).
class Entry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t extent_field() const { return at(0); }
    uint32_t size_field() const { return at(4); }
    uint32_t flags_address() const { return at(8); }
    uint8_t flags() const { return load<uint8_t>(at(8)); }
    uint32_t hash_address() const { return at(9); }
    uint32_t name() const { return at(10); }
};

constexpr uint32_t kMinRecordLength = 34;
constexpr uint32_t kDirectoryFlag = 2;
constexpr uint32_t kVersionSuffixBytes = 2;   // ";1" after the name of a file
constexpr uint8_t kDot = 46;
constexpr uint32_t kEntryBytes = 44;
constexpr uint32_t kFirstEntryOffset = 16;

}  // namespace

// Converts a raw record into `entry`: extent and size words, flags, the name (without the ";1" suffix of a
// file, NUL-terminated; "." and ".." names are normalised) and its hash. Returns the record's length, or 0
// when the record is too short to be valid.
uint32_t parse_directory_record(uint32_t raw_address, uint32_t entry_address) {
    GuestFrame frame(16);  // three saved registers and the return address
    const RawRecord raw(raw_address);
    const Entry entry(entry_address);
    if (raw.length() < kMinRecordLength) return 0;

    constexpr uint32_t kFieldBytes = 4;
    call_game<void>(kCopyBytes, raw.extent_field(), entry.extent_field(), kFieldBytes);
    call_game<void>(kCopyBytes, raw.size_field(), entry.size_field(), kFieldBytes);
    store<uint8_t>(entry.flags_address(), raw.flags());

    uint32_t name_length = raw.name_length();
    if ((entry.flags() & kDirectoryFlag) == 0) name_length -= kVersionSuffixBytes;
    call_game<void>(kCopyBytes, raw.name(), entry.name(), name_length);
    store<uint8_t>(entry.name() + name_length, 0);

    if (entry.flags() & kDirectoryFlag) {
        // The single-byte names 0 and 1 stand for "." and "..".
        const int8_t first = load<int8_t>(entry.name());
        if (first == 0) {
            store<uint8_t>(entry.name(), kDot);
        } else if (first == 1) {
            store<uint8_t>(entry.name(), kDot);
            store<uint8_t>(entry.name() + 1, kDot);
            store<uint8_t>(entry.name() + 2, 0);
        }
    }
    const uint32_t hash = call_game<uint32_t>(kNameHash, entry.name());
    store<uint8_t>(entry.hash_address(), hash);
    return raw.length();
}

// Looks up `name` in the directory table (entry count at +0, entries from +16). `exact` selects an exact
// instead of a case-folded comparison, which is attempted only on entries whose hash already matches.
// Returns the 1-based index of the match, or 0.
uint32_t find_directory_entry(uint32_t name, uint32_t table, uint32_t exact) {
    GuestFrame frame(28);  // five saved registers, the return address and the spilled `exact` argument
    store<uint32_t>(frame[0], exact);
    const int32_t count = load<int32_t>(table);
    const uint32_t hash = call_game<uint32_t>(kNameHash, name);
    uint32_t entry_address = table + kFirstEntryOffset;
    for (int32_t index = 0; index < count; ++index, entry_address += kEntryBytes) {
        const Entry entry(entry_address);
        if (load<uint8_t>(entry.hash_address()) != (hash & 0xFF)) continue;
        const uint32_t equal = call_game<uint32_t>(load<uint32_t>(frame[0]) == 1 ? kNamesEqualExact : kNamesEqualFolded,
                                                   name, entry.name());
        if (equal == 1) return static_cast<uint32_t>(index) + 1;
    }
    return 0;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03048C, file_parse_dir_record, game::engine::parse_directory_record)
VS2_GAME_FUNCTION(0x0C0305F2, file_find_dir_entry, game::engine::find_directory_entry)
