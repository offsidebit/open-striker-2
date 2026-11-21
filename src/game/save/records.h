// Records and constants shared by the memory-card (VMU) code: the mode block that selects the card-access handlers,
// the per-port drive records and their drive headers, open-file handles and the card's on-disk layout (root block,
// allocation table (FAT), directory entries).
//
// One view per record kind, one accessor per field; every accessor is exactly one load or store of the stated width.
// Offsets are in the accessor, with the field's meaning.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::save {

// --- The mode block ------------------------------------------------------------------------------------------

constexpr uint32_t kModeBlockPointer = 0x0C1B4964;   // word: address of the mode block
constexpr uint32_t kReadHandlerOffset = 12;          // mode block: (buffer, byte offset) -> 16-bit value
constexpr uint32_t kWriteHandlerOffset = 16;         // mode block: (buffer, byte offset, 16-bit value)

// --- Drive records and headers -------------------------------------------------------------------------------

constexpr uint32_t kDriveRecords = 0x0C1B4968;       // one record per port
constexpr uint32_t kDriveRecordBytes = 328;
constexpr int32_t kDriveCount = 8;
constexpr uint32_t kDriveHeaders = 0x0C1B93C8;       // one drive header per port
constexpr uint32_t kDriveHeaderBytes = 76;

// The state of a port's memory card: whether a card is there and mounted, and the work buffers (system block,
// allocation table, directory) cached for it.
class DriveRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_port(int32_t port) const { store<uint16_t>(at(0), static_cast<uint16_t>(port)); }
    int8_t enabled() const { return load<int8_t>(at(2)); }
    void set_enabled(uint8_t value) const { store<uint8_t>(at(2), value); }
    uint32_t kind() const { return load<uint32_t>(at(4)); }          // index into the per-kind table (see kKindTable)
    int8_t mounted() const { return load<int8_t>(at(8)); }
    void set_mounted(uint8_t value) const { store<uint8_t>(at(8), value); }
    void set_state_byte(uint32_t offset, uint8_t value) const { store<uint8_t>(at(offset), value); }  // +9..+12
    void set_word_14(uint16_t value) const { store<uint16_t>(at(14), value); }
    void set_table_blocks(uint32_t count) const { store<uint16_t>(at(16), static_cast<uint16_t>(count)); }
    void set_directory_blocks(uint32_t count) const { store<uint16_t>(at(18), static_cast<uint16_t>(count)); }
    void set_word_20(uint16_t value) const { store<uint16_t>(at(20), value); }
    uint32_t header() const { return load<uint32_t>(at(28)); }       // the port's drive header
    void set_header(uint32_t address) const { store<uint32_t>(at(28), address); }
    uint32_t root_block() const { return load<uint32_t>(at(32)); }   // buffer holding the root (system) block
    void set_root_block(uint32_t address) const { store<uint32_t>(at(32), address); }
    uint32_t table() const { return load<uint32_t>(at(36)); }        // buffer holding the allocation table
    void set_table(uint32_t address) const { store<uint32_t>(at(36), address); }
    uint32_t directory() const { return load<uint32_t>(at(40)); }    // buffer holding the directory blocks
    void set_directory(uint32_t address) const { store<uint32_t>(at(40), address); }
    uint32_t buffer() const { return load<uint32_t>(at(44)); }       // the whole work buffer of the drive
    void set_buffer(uint32_t address) const { store<uint32_t>(at(44), address); }
    uint32_t steps_done() const { return load<uint32_t>(at(48)); }   // progress of the running operation
    void set_steps_done(uint32_t value) const { store<uint32_t>(at(48), value); }
    uint32_t steps_total() const { return load<uint32_t>(at(52)); }
    void set_steps_total(uint32_t value) const { store<uint32_t>(at(52), value); }
    uint32_t scratch_a() const { return at(56); }                    // 16 bytes
    uint32_t scratch_b() const { return at(72); }                    // 256 bytes: one dirty byte per directory block
    uint32_t directory_dirty(uint32_t block) const { return at(72 + block); }
};

// Where the card's allocation table (FAT) and directory sit, and how many blocks the card has. The first words come
// from the root block (see kRootFatLocation).
class DriveHeader : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t table_limit() const { return load<int32_t>(at(0)); }     // highest valid table index
    uint32_t fat_location() const { return load<uint32_t>(at(12)); } // block number of the allocation table
    void set_fat_location(uint32_t value) const { store<uint32_t>(at(12), value); }
    int32_t fat_blocks() const { return load<int32_t>(at(16)); }     // its length in blocks
    uint32_t directory_location() const { return load<uint32_t>(at(20)); }
    int32_t directory_blocks() const { return load<int32_t>(at(24)); }
    uint32_t block_count() const { return load<uint32_t>(at(48)); }  // blocks on the card = allocation table entries
    int32_t leading_limit() const { return load<int32_t>(at(56)); }  // limit of the leading-run count of free blocks
};

// Per-kind progress step counts: 80-byte entries at kKindTable, indexed by the drive record's kind.
constexpr uint32_t kKindTable = 0x0C18A9A8, kKindEntryBytes = 80;
constexpr uint32_t kKindMountSteps = 0;      // word: progress steps of mounting a card
constexpr uint32_t kKindCloseSteps = 12;     // word: progress steps of closing a file
constexpr uint32_t kKindWriteSteps = 44;     // word: progress steps of writing a file, before its blocks

// --- Open files ----------------------------------------------------------------------------------------------

constexpr uint32_t kFileHandleBytes = 72;
constexpr uint32_t kNoBlock = 0xFFFF;        // first-block value of a file that has no block yet
constexpr int32_t kModeWrite = 1;            // a handle that is being written
constexpr uint32_t kGameFile = 1;            // handle kind of a game file (directory type 204)

class FileHandle : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int8_t copy_protect() const { return load<int8_t>(at(1)); }
    void set_copy_protect(uint8_t value) const { store<uint8_t>(at(1), value); }
    int16_t header_offset() const { return load<int16_t>(at(2)); }   // in blocks
    void set_header_offset(uint16_t value) const { store<uint16_t>(at(2), value); }
    uint32_t mode() const { return load<uint32_t>(at(4)); }          // 0 when nothing was written, 1 = being written
    void set_mode(int32_t value) const { store<int32_t>(at(4), value); }
    uint32_t kind() const { return load<uint32_t>(at(8)); }          // 1 for a game file
    void set_kind(int32_t value) const { store<int32_t>(at(8), value); }
    uint32_t name() const { return at(16); }                         // 12 characters, NUL-terminated
    uint32_t date() const { return at(32); }                         // BCD time stamp, 8 bytes
    uint32_t drive() const { return load<uint32_t>(at(40)); }
    void set_drive(uint32_t value) const { store<uint32_t>(at(40), value); }
    uint32_t entry() const { return load<uint32_t>(at(44)); }        // directory entry index
    void set_entry(int32_t value) const { store<int32_t>(at(44), value); }
    uint32_t size() const { return load<uint32_t>(at(48)); }         // in blocks
    void set_size(int32_t value) const { store<int32_t>(at(48), value); }
    uint32_t blocks_left() const { return load<uint32_t>(at(52)); }  // blocks still to read
    void set_blocks_left(uint32_t value) const { store<uint32_t>(at(52), value); }
    uint32_t first_block() const { return load<uint32_t>(at(56)); }  // set by the first block written (kNoBlock before)
    void set_first_block(uint32_t value) const { store<uint32_t>(at(56), value); }
    uint32_t last_block() const { return load<uint32_t>(at(60)); }   // the block written last (the chain's tail)
    void set_last_block(uint32_t value) const { store<uint32_t>(at(60), value); }
    uint32_t block() const { return load<uint32_t>(at(64)); }        // the next block to read
    void set_block(uint32_t value) const { store<uint32_t>(at(64), value); }
};

// --- The card's layout ---------------------------------------------------------------------------------------

constexpr uint32_t kBlockBytes = 512;
constexpr uint32_t kBlockShift = 9;          // 512-byte blocks

// Byte offsets of the root block's fields (standard memory card layout).
constexpr uint32_t kRootFatLocation = 70;
constexpr uint32_t kRootDirectoryLocation = 74;

// Allocation table values.
constexpr uint32_t kFreeBlock = 0xFFFC;
constexpr uint32_t kTakenBlock = 0xFFFA;     // the end-of-chain value: in use (also marks a block as bad)
constexpr uint32_t kUnusableBlock = 0xFFFF;  // neither free nor part of a chain

// Directory entries (32 bytes each, standard layout).
constexpr uint32_t kEntryStride = 32;
constexpr uint32_t kEntryType = 0, kEntryCopyProtect = 1, kEntryFirstBlock = 2, kEntryName = 4, kEntryDate = 16;
constexpr uint32_t kEntrySize = 24, kEntryHeaderOffset = 26;
constexpr uint32_t kNameBytes = 12, kDateBytes = 8;
constexpr uint8_t kEntryTypeData = 51, kEntryTypeGame = 204;

}  // namespace vs2::game::save
