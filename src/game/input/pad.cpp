// Controller (pad) status helpers built on the Maple context.
#include <cstdint>

#include "abi.h"
#include "guest.h"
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

// Maple frame decoding.
constexpr uint8_t kCommandDeviceInfo = 1;
constexpr uint8_t kCodeAttached = 5;
constexpr uint8_t kStatusNone = 0xFF;
constexpr int32_t kStatusPresentLimit = 0xE0;

constexpr uint32_t kPadGetSlotEntry = 0x0C032270;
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

// Sets byte 0 of a frame to 1 when the device answered as attached. Returns 0.
int decode_status_a(uint32_t frame_address) {
    const PadFrame frame(frame_address);
    const uint8_t command = frame.command();
    const uint8_t code = frame.code();
    if (command == kCommandDeviceInfo) {
        frame.set_attached(code == kCodeAttached ? 1 : 0);
    } else if (code == 0 || code == kStatusNone) {
        frame.set_attached(0);
    } else {
        frame.set_attached(1);
    }
    return 0;
}

// Reads the four-byte word at *source and stores its bytes at +8..+11 of the
// record, in memory order or reversed depending on the context's byte-order
// flag; then derives the word at +20 from the first byte (-1 when it is 0xFF,
// 0 when below 0xE0, otherwise the word following the source). Returns 0.
int read_status_word(uint32_t record_address, uint32_t source) {
    const PadDeviceRecord record(record_address);
    const uint32_t word = load<uint32_t>(source);
    const uint32_t next_source = source + 4;
    const uint32_t order = MapleContext::current().byte_order_flag();
    for (uint32_t i = 0; i < 4; ++i) {
        const uint8_t byte = static_cast<uint8_t>(word >> (8 * i));
        record.set_status_byte(order == 1 ? 3 - i : i, byte);
    }
    const uint8_t first = record.first_status_byte();
    if (first == kStatusNone) {
        record.set_derived_word(0xFFFFFFFF);
    } else if (static_cast<int32_t>(first) < kStatusPresentLimit) {
        record.set_derived_word(0);
    } else {
        record.set_derived_word(load<uint32_t>(next_source));
    }
    return 0;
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
    constexpr uint32_t kSavedBytes = 32;  // seven registers and the return address
    // Analog fields: {capability bit, slot halfword, summary halfword}.
    constexpr uint32_t kAnalogFields[][3] = {{0x00020000, 26, 24}, {0x00010000, 24, 26},
                                             {0x00040000, 28, 28}, {0x00080000, 30, 30}};
    GuestFrame frame(kSavedBytes);
    uint32_t summary_address = kSummaries;
    for (int32_t port = 0; port < kPorts; ++port, summary_address += kSummaryStride) {
        const PortSummary summary(summary_address);
        summary.set_word_12(0);
        summary.set_word_16(0);
        summary.set_word_20(0);
        const PadSlot slot(call_game<uint32_t>(kPadGetSlotEntry, static_cast<uint32_t>(port) * kSlotsPerPort));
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
VS2_GAME_FUNCTION(0x0C03E40A, maple_decode_attached_status, game::input::decode_status_a)
VS2_GAME_FUNCTION(0x0C03E450, maple_read_status_word, game::input::read_status_word)
VS2_GAME_FUNCTION(0x0C032270, pad_get_slot_entry, game::input::pad_slot_entry)
VS2_GAME_FUNCTION(0x0C1232F2, maple_refresh_port_summaries, game::input::refresh_port_summaries)
