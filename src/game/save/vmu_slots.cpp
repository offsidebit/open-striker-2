// Memory-card slot scans: per-slot presence masks, flags and the overall count, each walking the eight slots
// through the shared scan index.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kScanIndex = 0x0C349F25;      // byte: slot being examined (shared with the callees)
constexpr uint32_t kPresentMask = 0x0C349F26;    // byte: bit per slot that holds a card
constexpr uint32_t kSlotStatusBytes = 0x0C349F0E;// byte per slot: status copied from the slot record
constexpr uint32_t kSlotFlags = 0x0C349E30;      // byte: bit per slot that passed the file check
constexpr uint32_t kFileCheckArgument = 0x0C17FD78;
constexpr uint32_t kSlotCount = 8;

constexpr uint32_t kGetSlotRecord = 0x0C121F86;  // (index) -> record address
constexpr uint32_t kSlotReady = 0x0C022A12;      // (index) -> nonzero when the slot's device answers
constexpr uint32_t kGuardedCall = 0x0C1220D2;    // (index, argument) -> status code

constexpr uint32_t kRecordPresent = 0;           // halfword: nonzero when a card is present
constexpr uint32_t kRecordStatus = 58;           // byte, and halfword for the free-block count
constexpr uint32_t kStatusBlocksShort = 0xFFFFFF05;  // -251: reported by the guarded call

// Outcome codes stored by count_present; a code replaces the stored one only when that is larger.
constexpr uint8_t kResultOk = 0;
constexpr uint8_t kResultOther = 4;
constexpr uint8_t kResultNoSpace = 3;
constexpr uint8_t kResultPartial = 2;
constexpr uint8_t kResultNotReady = 5;

uint32_t slot_record(uint32_t index) { return call_game<uint32_t>(kGetSlotRecord, index); }
uint32_t slot_ready(uint32_t index) { return call_game<uint32_t>(kSlotReady, index); }

uint32_t current_index() { return load<uint8_t>(kScanIndex); }

void advance_index() { store<uint8_t>(kScanIndex, static_cast<uint8_t>(load<uint8_t>(kScanIndex) + 1)); }

}  // namespace

// Sets `*mask` to the bits of the slots whose device answers and whose record shows a card.
void build_present_mask(uint32_t mask) {
    GuestFrame frame(28);
    store<uint8_t>(kScanIndex, 0);
    store<uint8_t>(mask, 0);
    do {
        const uint32_t record = slot_record(current_index());
        if (slot_ready(current_index()) != 0 && load<uint16_t>(record + kRecordPresent) != 0) {
            store<uint8_t>(mask, load<uint8_t>(mask) | (1u << current_index()));
        }
        advance_index();
    } while (current_index() < kSlotCount);
}

// Refreshes the per-slot status bytes and the present mask: a slot whose device does not answer loses its
// mask bit; one with a card gets its status byte copied and its bit set; an empty one is left alone.
void update_present_bits() {
    GuestFrame frame(28);
    store<uint8_t>(kScanIndex, 0);
    do {
        const uint32_t record = slot_record(current_index());
        store<uint8_t>(kSlotStatusBytes + current_index(), 0);
        const uint32_t bit = 1u << current_index();
        if (slot_ready(current_index()) == 0) {
            store<uint8_t>(kPresentMask, load<uint8_t>(kPresentMask) & ~bit);
        } else if (load<uint16_t>(record + kRecordPresent) != 0) {
            store<uint8_t>(kSlotStatusBytes + current_index(), load<uint8_t>(record + kRecordStatus));
            store<uint8_t>(kPresentMask, load<uint8_t>(kPresentMask) | bit);
        }
        advance_index();
    } while (current_index() < kSlotCount);
}

// Writes the status of slot `slot` (a byte) for the file check argument `file` to out[0] and the slot number to
// out[1]: 5 when the slot's device does not answer; nothing at all when no card is present; otherwise from the
// guarded call's code: for -251, 3 unless `mayCreate` (a byte) is set and the free-block count (record +58)
// reaches `blocksNeeded` (the stack argument), then 2 - the count is read and compared a second time and, should
// that fall short, nothing is stored; any other nonzero code gives 4, zero gives 0.
void get_slot_status(uint32_t file, uint32_t slot, uint32_t out, uint32_t mayCreate) {
    const uint32_t blocksNeeded = stack_argument(0);
    GuestFrame frame(28);   // two saved registers, pr and 16 bytes of locals
    const uint32_t index = slot & 0xFF;
    const uint32_t record = slot_record(index);
    if (slot_ready(index) == 0) {
        store<uint8_t>(out, kResultNotReady);
    } else {
        if (load<int16_t>(record + kRecordPresent) == 0) return;
        const uint32_t code = call_game<uint32_t>(kGuardedCall, index, file);
        const auto enough_blocks = [&] { return load<uint16_t>(record + kRecordStatus) >= blocksNeeded; };
        if (code == kStatusBlocksShort) {
            if ((mayCreate & 0xFF) == 0 || !enough_blocks()) {
                store<uint8_t>(out, kResultNoSpace);
            } else {
                if (!enough_blocks()) return;
                store<uint8_t>(out, kResultPartial);
            }
        } else {
            store<uint8_t>(out, code != 0 ? kResultOther : kResultOk);
        }
    }
    store<uint8_t>(out + 1, static_cast<uint8_t>(slot));
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11C48E, vmu_build_present_mask, game::save::build_present_mask)
VS2_GAME_FUNCTION(0x0C11D912, vmu_update_present_bits, game::save::update_present_bits)
VS2_GAME_FUNCTION(0x0C11D764, vmu_get_slot_status, game::save::get_slot_status)
