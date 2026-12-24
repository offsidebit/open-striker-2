// Controller (pad) status helpers.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/functions.h"
#include "records.h"

namespace vs2::game::input {
namespace {

// pad_fill_status
constexpr uint32_t kPadModeFlag = 0x0C1B24EC;  // word: selects the default markers
constexpr uint32_t kPadStatusTag = 0x0C12A614;        // word stored at +36 of every cleared status

// pad_map_status_code
constexpr uint8_t kCodeNoDevice = 0xFF;
constexpr uint8_t kCodeFunctionMissing = 0xFC;
constexpr uint32_t kResultFunctionMissing = 0xFF0000FC;
constexpr uint32_t kResultOther = 0xFF000000;

constexpr uint32_t kPadSlotTable = 0x0C1B1FAC;  // controller slot records of 52 bytes
constexpr uint32_t kPadSlotStride = 52;

}  // namespace

// Controller slot record `index`. The offset is a 16-bit product (muls.w), sign-extended as the original does.
uint32_t pad_slot_entry(uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(multiply_s16(index, kPadSlotStride)))) +
           kPadSlotTable;
}

// Zeroes the first two words of a pad status record and fills the rest with
// the defaults for the current mode (+8..+20 are -1/0 markers), then clears
// the halfwords at +24..+34 and the word at +40 and tags +36.
void pad_fill_status(uint32_t status_address) {
    const PadStatus status(status_address);
    status.set_word_0(0);
    status.set_word_4(0);
    const uint32_t mode = load<uint32_t>(kPadModeFlag);
    if (mode == 0) {
        status.set_marker_8(0);
        status.set_marker_12(0xFFFFFFFF);
        status.set_marker_16(0);
        status.set_marker_20(0);
    } else {
        status.set_marker_8(0xFFFFFFFF);
        status.set_marker_12(0);
        status.set_marker_16(0xFFFFFFFF);
        status.set_marker_20(0xFFFFFFFF);
    }
    status.set_half(24, 0);
    status.set_half(26, 0);
    status.set_half(34, 0);
    status.set_half(32, 0);
    status.set_half(30, 0);
    status.set_half(28, 0);
    status.set_word_40(0);
    status.set_tag(kPadStatusTag);
}

// Maps the status byte at +4 of a record (third argument) to a result code:
// 0 for the usual codes, 0xFF0000FC for 0xFC, otherwise 0xFF000000.
uint32_t pad_map_status_code(uint32_t, uint32_t, uint32_t record) {
    const uint8_t code = PadDeviceRecord(record).status_code();
    if (code == 0 || code == 5 || code == 6 || code == 8) return 0;
    if (code == kCodeFunctionMissing) return kResultFunctionMissing;
    if (code == kCodeNoDevice) return 0;
    return kResultOther;
}

// Rebuilds the four port summary records (40 bytes from 0x0C362338) from the controller slot records: a
// capability class from the slot's capability word (2047 when all of its low 11 bits are set; else 0x0F06FE
// with class bit 2 or 1 for the wider/narrower standard sets; else -2), copies of four slot words, and the
// halfwords of the analog fields the capability word announces.
void refresh_port_summaries() {
    constexpr uint32_t kSummaries = 0x0C362338;
    constexpr uint32_t kSummaryStride = 40;
    constexpr int32_t kPorts = 4;
    constexpr uint32_t kSlotsPerPort = 6;
    constexpr uint32_t kCapsAll = 2047, kCapsWide = 0x003F06FE, kCapsStandard = 0x000F06FE;
    constexpr int32_t kCapsUnknown = -2;
    // Analog fields: {capability bit, slot halfword, summary halfword}.
    constexpr uint32_t kAnalogFields[][3] = {
        {0x00020000, 26, 24}, {0x00010000, 24, 26}, {0x00040000, 28, 28}, {0x00080000, 30, 30}};
    uint32_t summary_address = kSummaries;
    for (int32_t port = 0; port < kPorts; ++port, summary_address += kSummaryStride) {
        const PortSummary summary(summary_address);
        summary.set_word_12(0);
        summary.set_word_16(0);
        summary.set_word_20(0);
        const PadSlot slot(call::pad_get_slot_entry(static_cast<uint32_t>(port) * kSlotsPerPort));
        summary.set_class_bits(0);
        const auto caps = [&slot] { return slot.capabilities(); };
        if ((caps() & kCapsAll) == kCapsAll) {
            summary.set_capability_class(kCapsAll);
            summary.set_class_bits(summary.class_bits() | 4);
        } else if ((caps() & kCapsWide) == kCapsWide) {
            summary.set_capability_class(kCapsStandard);
            summary.set_class_bits(summary.class_bits() | 2);
        } else if ((caps() & kCapsStandard) == kCapsStandard) {
            summary.set_capability_class(kCapsStandard);
            summary.set_class_bits(summary.class_bits() | 1);
        } else {
            summary.set_capability_class_signed(kCapsUnknown);
        }
        summary.set_capabilities(caps());
        summary.set_word_12(slot.word_16());
        summary.set_word_16(slot.word_20());
        summary.set_word_20(slot.word_8());
        const uint32_t announced = caps();
        for (const auto& field : kAnalogFields) {
            if ((field[0] & announced) != 0) summary.set_half(field[2], slot.half(field[1]));
        }
    }
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C031EC4, maple_fill_pad_status, game::input::pad_fill_status)
VS2_GAME_FUNCTION(0x0C03210A, maple_map_status_code, game::input::pad_map_status_code)
VS2_GAME_FUNCTION(0x0C032270, pad_get_slot_entry, game::input::pad_slot_entry)
VS2_GAME_FUNCTION(0x0C1232F2, maple_refresh_port_summaries, game::input::refresh_port_summaries)
