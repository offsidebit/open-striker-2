// The memory-card scan screen's status: whether the scanned slot's card has room for the save, and the text rows
// showing the scanned pad and the goal record's sides.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kScanSlotIndex = 0x0C349F25;  // byte: the slot being scanned
constexpr uint32_t kGoalRecord = 0x0C29E1A0;     // the last goal's record
constexpr uint32_t kGoalSidesField = 12;         // halfword: two 2-bit side fields (bits 0..1 and 2..3)

// Copies `count` bytes from `source` to `destination` (the originals' do-while byte loops, safe point at
// `loopHead` between bytes). Returns the destination after the last byte.
uint32_t copy_text(uint32_t destination, uint32_t source, uint32_t count, uint32_t loopHead) {
    for (uint32_t i = 0;;) {
        store<uint8_t>(destination++, load<uint8_t>(source + i));
        if (++i >= count) break;
        loop_back_edge(loopHead);
    }
    return destination;
}

}  // namespace

// vmu_scan_slot_records: 1 when the scanned slot's card responds and its record's free-block count (halfword +58)
// is at least the blocks needed (word 0C349F3C), else 0.
uint32_t vmu_scan_slot_has_room(void) {
    constexpr uint32_t kSlotResponds = 0x0C022A12;  // vmu_slot_responds_thunk(slot) -> nonzero when usable
    constexpr uint32_t kSlotRecord = 0x0C121F86;    // vmu_get_slot_record(slot) -> record
    constexpr uint32_t kBlocksNeeded = 0x0C349F3C;
    constexpr uint32_t kRecordFreeBlocks = 58;
    GuestFrame frame(8);  // r13 and pr
    if (call_game<uint32_t>(kSlotResponds, static_cast<uint32_t>(load<uint8_t>(kScanSlotIndex))) == 0) return 0;
    const uint32_t record = call_game<uint32_t>(kSlotRecord, static_cast<uint32_t>(load<uint8_t>(kScanSlotIndex)));
    return load<uint32_t>(kBlocksNeeded) > load<uint16_t>(record + kRecordFreeBlocks) ? 0 : 1;
}

// vmu_draw_scan_pad: writes the 12-character pad row at `out`: the first ten characters of the template at
// 0C17FDAA, then the digits '0' + `pad` (0 when above 8) and '0' + `slot` (0 when above 9).
void vmu_draw_scan_pad(uint32_t out, uint32_t pad, uint32_t slot) {
    constexpr uint32_t kTemplate = 0x0C17FDAA, kTemplateBytes = 11, kCopied = 10;
    GuestFrame frame(16);  // pr and the 11-byte template
    copy_bytes(frame[0], kTemplate, kTemplateBytes);
    if ((pad & 0xFF) > 8) pad = 0;
    if ((slot & 0xFF) > 9) slot = 0;
    out = copy_text(out, frame[0], kCopied, 0x0C11DD18);
    store<uint8_t>(out, static_cast<uint8_t>(pad + '0'));
    store<uint8_t>(out + 1, static_cast<uint8_t>(slot + '0'));
}

// vmu_draw_scan_status: writes the 32-character status row at `out`: 18 characters of the template at 0C17FD85,
// three of the first side's name, four of 0C17FD98, three of the second side's name and four of 0C17FD9D. A side
// whose 2-bit field of the goal record is 1 or 3 is named by the strings at 0C17FDA2 / 0C17FDA6; otherwise the name
// passed in (`first`, `second`) is used.
void vmu_draw_scan_status(uint32_t out, uint32_t first, uint32_t second) {
    constexpr uint32_t kSideOne = 1, kSideThree = 3;
    constexpr uint32_t kFirstSideBits = 2, kSecondSideBits = 514;  // 2 bits at bit 0 / at bit 2
    GuestFrame frame(56);  // two saved registers, pr and 44 bytes of strings
    const uint32_t lead = frame[24], middle = frame[16], tail = frame[8], nameOne = frame[4], nameThree = frame[0];
    copy_bytes(lead, 0x0C17FD85, 19);
    copy_bytes(middle, 0x0C17FD98, 5);
    copy_bytes(tail, 0x0C17FD9D, 5);
    copy_bytes(nameOne, 0x0C17FDA2, 4);
    copy_bytes(nameThree, 0x0C17FDA6, 4);
    const auto side_name = [&](uint32_t bits, uint32_t name) {
        if (bitfield_extract_s16(kGoalRecord + kGoalSidesField, bits) == kSideOne) return nameOne;
        if (bitfield_extract_s16(kGoalRecord + kGoalSidesField, bits) == kSideThree) return nameThree;
        return name;
    };
    first = side_name(kFirstSideBits, first);
    second = side_name(kSecondSideBits, second);
    out = copy_text(out, lead, 18, 0x0C11DC8C);
    out = copy_text(out, first, 3, 0x0C11DC9E);
    out = copy_text(out, middle, 4, 0x0C11DCB4);
    out = copy_text(out, second, 3, 0x0C11DCC4);
    copy_text(out, tail, 4, 0x0C11DCD8);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11CF16, vmu_scan_slot_records, game::save::vmu_scan_slot_has_room)
VS2_GAME_FUNCTION(0x0C11DCF0, vmu_draw_scan_pad, game::save::vmu_draw_scan_pad)
VS2_GAME_FUNCTION(0x0C11DBB6, vmu_draw_scan_status, game::save::vmu_draw_scan_status)
