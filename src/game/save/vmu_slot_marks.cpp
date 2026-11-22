// Memory-card slot marks for the card screens: one bit per slot (eight slots) in a byte mask, telling which slots
// hold the game's config file and which can be offered for loading or saving.
//
// Both scans stay on a slot whose device answers while its record is still empty (record halfword +0 is 0): the
// card service fills the record over time, and the slot is examined again after the loop's back-edge.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotCount = 8;
constexpr uint32_t kScanIndex = 0x0C349F25;       // byte: slot being examined (the card service uses it too)
constexpr uint32_t kConfigFileSlots = 0x0C349E30; // byte: bit per slot whose config file passed the check
constexpr uint32_t kUsableSlots = 0x0C349F26;     // byte: bit per slot offered by the card screen
constexpr uint32_t kSlotStatusBytes = 0x0C349F0E; // byte per slot: status copied from the slot record
constexpr uint32_t kListedFiles = 0x0C349F23;     // signed byte: number of game files the scan listed
constexpr uint32_t kListEntries = 0x0C349E36;     // 16 bytes per listed file
constexpr uint32_t kListTypes = 0x0C349ED6;       // filled by save_entry_scan
constexpr uint32_t kConfigFileName = 0x0C17FD78;  // "VS2_DATA_CNF"

constexpr uint32_t kGetSlotRecord = 0x0C121F86;   // vmu_get_slot_record(slot) -> record
constexpr uint32_t kSlotResponds = 0x0C022A12;    // vmu_slot_responds_thunk(slot) -> nonzero when the device answers
constexpr uint32_t kCheckFile = 0x0C1220D2;       // ta_guarded_call(slot, name) -> 0 when the file checks out
constexpr uint32_t kScanEntries = 0x0C121FCE;  // save_entry_scan(slot, entries, &count, types) -> nonzero on error

constexpr uint32_t kRecordFilled = 0;  // halfword: 0 until the card service has filled the record
constexpr uint32_t kRecordStatus = 58;  // byte: slot status; as a halfword, the card's free blocks

constexpr uint32_t kSaveFileType = 3;  // the file type for which free space makes a slot usable

constexpr uint32_t kConfigFrameBytes = 28;  // r8..r13 and the return address
constexpr uint32_t kUsableFrameBytes = 36;  // r8..r13, the return address and the two arguments

// The slot's bit in a mask (shad: the count is taken modulo 32).
uint32_t slot_bit(uint32_t slot) { return 1u << (slot & 31); }

void set_bits(uint32_t mask, uint32_t bits) { store<uint8_t>(mask, static_cast<uint8_t>(load<uint8_t>(mask) | bits)); }
void clear_bits(uint32_t mask, uint32_t bits) {
    store<uint8_t>(mask, static_cast<uint8_t>(load<uint8_t>(mask) & ~bits));
}

uint32_t scan_index() { return load<uint8_t>(kScanIndex); }

}  // namespace

// Marks the slots holding a config file that passes the check: a slot whose device does not answer, or whose file
// fails, loses its bit in the config-file mask; one that passes gets it.
void mark_config_file_slots() {
    GuestFrame frame(kConfigFrameBytes);
    for (uint32_t slot = 0;;) {
        const uint32_t record = call_game<uint32_t>(kGetSlotRecord, slot);
        const uint32_t bit = slot_bit(slot);
        if (call_game<uint32_t>(kSlotResponds, slot) == 0) {
            clear_bits(kConfigFileSlots, bit);
            ++slot;
        } else if (load<int16_t>(record + kRecordFilled) != 0) {
            if (call_game<int32_t>(kCheckFile, slot, kConfigFileName) == 0) {
                set_bits(kConfigFileSlots, bit);
            } else {
                clear_bits(kConfigFileSlots, bit);
            }
            ++slot;
        }
        if (slot >= kSlotCount) break;
        loop_back_edge(0x0C11D9A6);
    }
}

// Marks the slots the card screen can offer, walking the shared scan index (which the card service may also move,
// hence the index is read afresh at every use): each answering slot gets its status byte copied and its game files
// listed; its bit is set when files were listed, or - for file type `fileType` 3 - when its free blocks reach
// `minimumBlocks`, and cleared otherwise (a failed scan clears it first). A slot whose device does not answer loses
// its bit.
void mark_usable_slots(uint8_t fileType, uint32_t minimumBlocks) {
    GuestFrame frame(kUsableFrameBytes);
    store<uint8_t>(frame[0], fileType);
    store<uint32_t>(frame[4], minimumBlocks);
    store<uint8_t>(kScanIndex, 0);
    for (;;) {
        const uint32_t record = call_game<uint32_t>(kGetSlotRecord, scan_index());
        store<uint8_t>(kSlotStatusBytes + scan_index(), 0);
        bool advance = true;
        if (call_game<uint32_t>(kSlotResponds, scan_index()) == 0) {
            clear_bits(kUsableSlots, slot_bit(scan_index()));
        } else {
            store<uint8_t>(kListedFiles, 0);
            if (load<int16_t>(record + kRecordFilled) == 0) {
                advance = false;
            } else {
                store<uint8_t>(kSlotStatusBytes + scan_index(), load<uint8_t>(record + kRecordStatus));
                if (call_game<int32_t>(kScanEntries, scan_index(), kListEntries, kListedFiles, kListTypes) != 0) {
                    clear_bits(kUsableSlots, slot_bit(scan_index()));
                }
                bool usable = load<int8_t>(kListedFiles) != 0;
                if (!usable && load<uint8_t>(frame[0]) == kSaveFileType) {
                    usable = load<uint16_t>(record + kRecordStatus) >= load<uint32_t>(frame[4]);
                }
                if (usable) {
                    set_bits(kUsableSlots, slot_bit(scan_index()));
                } else {
                    clear_bits(kUsableSlots, slot_bit(scan_index()));
                }
            }
        }
        if (advance) store<uint8_t>(kScanIndex, static_cast<uint8_t>(scan_index() + 1));
        if (scan_index() >= kSlotCount) break;
        loop_back_edge(0x0C11DA28);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11D996, vmu_mark_config_file_slots, game::save::mark_config_file_slots)
VS2_GAME_FUNCTION(0x0C11DA0E, vmu_mark_usable_slots, game::save::mark_usable_slots)
