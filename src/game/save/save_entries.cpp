// Per-port entries of the saved configuration: the default button-slot assignment written for a port and the
// bit masks derived from the stored assignment.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

// The saved per-port assignment bytes (8 per port) of the saved configuration.
class PortSaveBytes : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_byte(uint32_t index, uint8_t v) const { store<uint8_t>(at(index), v); }
    int32_t assignment(uint32_t index) const { return load<int8_t>(at(index)); }   // signed: selects a mask entry
};

// A mask entry of halfwords (five per port).
class MaskEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_half(uint32_t index, uint16_t v) const { store<uint16_t>(at(2 * index), v); }
    uint32_t half(uint32_t index) const { return load<uint16_t>(at(2 * index)); }
};

constexpr uint32_t kSaveBase = 0x0C2DB4B4;        // saved configuration; 8 bytes per port from +2
constexpr uint32_t kSaveBytesOffset = 2;
constexpr uint32_t kSaveBytesPerPort = 8;
constexpr uint32_t kMaskEntries = 0x0C361F28;     // 10 bytes (five halfwords) per port
constexpr uint32_t kMaskEntryBytes = 10;
constexpr uint32_t kBitTable = 0x0C1A06CC;        // halfwords OR-ed into the entries
constexpr uint32_t kCopiedEntries = 0x0C361F18;

constexpr uint32_t kGetPortState = 0x0C1233B4;    // (port) -> address of the port's state word
constexpr uint32_t kApplyMasks = 0x0C11553C;      // (port, a, b, c, d on the stack)
constexpr uint32_t kCopyPortBlock = 0x0C110D84;   // (port) copies the port's saved bytes

constexpr uint32_t kDefaultState = 2047;          // port state word value that selects the first layout
constexpr uint32_t kBitTableCount = 4;
constexpr uint32_t kHalfwordsPerEntry = 5;

}  // namespace

// Writes the default eight-byte assignment for `port` into the saved configuration (the first four bytes
// depend on the port's state word) and then tail-calls the routine that copies the port's block out.
uint32_t save_init_slot_entry(uint32_t port) {
    constexpr uint8_t kLayoutDefault[4] = {0, 4, 1, 2};
    constexpr uint8_t kLayoutOther[4] = {0, 2, 1, 3};
    constexpr uint8_t kCommonBytes[4] = {4, 4, 3, 4};   // bytes 4..7
    {
        GuestFrame frame(16);  // two saved registers, the return address and the spilled state address
        const uint32_t state = call_game<uint32_t>(kGetPortState, port);
        store<uint32_t>(frame[0], state);
        const uint32_t block = kSaveBase + kSaveBytesOffset + port * kSaveBytesPerPort;
        const uint8_t* layout = load<uint32_t>(state) == kDefaultState ? kLayoutDefault : kLayoutOther;
        for (uint32_t i = 0; i < 4; ++i) PortSaveBytes(block).set_byte(i, layout[i]);
        for (uint32_t i = 0; i < 4; ++i) PortSaveBytes(block).set_byte(4 + i, kCommonBytes[i]);
    }
    return tail_call_game<uint32_t>(kCopyPortBlock, port);
}

// Rebuilds the five-halfword mask entry of `port` from its saved assignment bytes (the first four select
// entries to OR the bit table into; two more pairs depend on the port state) and reports it to the mask
// handler. Returns that handler's result.
uint32_t save_update_record(uint32_t port) {
    GuestFrame frame(28);  // five saved registers, the return address and the spilled entry address
    const uint32_t state = call_game<uint32_t>(kGetPortState, port);
    store<uint32_t>(frame[0], state);
    const uint32_t entry = kMaskEntries + port * kMaskEntryBytes;
    const uint32_t block = kSaveBase + kSaveBytesOffset + port * kSaveBytesPerPort;
    for (uint32_t i = 0; i < kHalfwordsPerEntry; ++i) MaskEntry(entry).set_half(i, 0);

    for (uint32_t j = 0; j < kBitTableCount; ++j) {
        const int32_t index = PortSaveBytes(block).assignment(j);
        const uint32_t slot = entry + (static_cast<uint32_t>(index) << 1);
        store<uint16_t>(slot, load<uint16_t>(slot) | load<uint16_t>(kBitTable + 2 * j));
    }

    // The default layout takes bytes 6 and 7 of the assignment, the other layout bytes 4 and 5.
    const uint32_t first = load<uint32_t>(state) == kDefaultState ? 6 : 4;
    store<uint32_t>(frame[0], entry);
    const uint32_t first_slot =
        entry + (static_cast<uint32_t>(static_cast<int32_t>(PortSaveBytes(block).assignment(first))) << 1);
    store<uint16_t>(first_slot, load<uint16_t>(first_slot) | load<uint16_t>(kBitTable + 8));
    const uint32_t second_slot =
        load<uint32_t>(frame[0]) +
        (static_cast<uint32_t>(static_cast<int32_t>(PortSaveBytes(block).assignment(first + 1))) << 1);
    store<uint16_t>(second_slot, load<uint16_t>(second_slot) | load<uint16_t>(kBitTable + 10));

    GuestFrame argument(4);  // the fifth argument of the handler
    store<uint32_t>(argument[0], MaskEntry(entry).half(3));
    // The handler leaves r0 alone, so the original returns the last value it loaded into r0: the second
    // halfword of the entry, sign-extended.
    g_cpu.r[0] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(MaskEntry(entry).half(1))));
    return call_game<uint32_t>(kApplyMasks, port, MaskEntry(entry).half(0), MaskEntry(entry).half(1),
                               MaskEntry(entry).half(2));
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C110E3C, save_init_slot_entry, game::save::save_init_slot_entry)
VS2_GAME_FUNCTION(0x0C1117F2, save_update_record, game::save::save_update_record)
