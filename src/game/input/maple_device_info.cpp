// Parsing a Maple DEVICE_INFO reply (function code, three function data words, area code, connector direction,
// product name, licence, standby and maximum power) into a unit's 120-byte device record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/records.h"

namespace vs2::game::input {
namespace {

// Device record fields.
constexpr uint32_t kFunction = 0;          // u32 function code, assembled from the reply's first four bytes
constexpr uint32_t kFunctionData = 4;      // three words, copied byte by byte
constexpr uint32_t kFunctionDataBytes = 4;
constexpr uint32_t kExpansionFlag = 16;    // s8, set elsewhere: picks how the direction byte is decoded
constexpr uint32_t kAreaCode = 17;         // u8
constexpr uint32_t kDirectionA = 18;       // u8
constexpr uint32_t kDirectionB = 19;       // u8
constexpr uint32_t kProductName = 20;      // 30 characters, then a zero at +50 and +51
constexpr uint32_t kNameEnd = 50, kNamePad = 51;
constexpr uint32_t kLicence = 52;          // 60 characters, then a zero at +112
constexpr uint32_t kLicenceEnd = 112;
constexpr uint32_t kStandbyPower = 116;    // u16
constexpr uint32_t kMaximumPower = 118;    // u16
constexpr uint32_t kNameBytes = 30, kLicenceBytes = 60;

constexpr uint32_t kPayloadOffset = 4;              // the reply's frame header
constexpr uint32_t kDirectionTable = 0x0C18AB40;    // u8 per value of the direction byte's low nibble
constexpr uint32_t kStatusMode = 4292;              // driver context word
constexpr uint32_t kWideNameMode = 1;               // status mode 1: 31 name bytes from the direction byte

// Copies `count` bytes from `source` to `destination` and returns the address after the last byte read.
uint32_t copy_reply_bytes(uint32_t destination, uint32_t source, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) store<uint8_t>(destination + i, load<uint8_t>(source + i));
    return source + count;
}

uint32_t reply_byte(uint32_t source, uint32_t index) { return load<uint8_t>(source + index); }

}  // namespace

// maple_parse_device_info: fills the device record `record` from the reply frame `reply` (the second argument is
// not used). In status mode 1 the name is taken as 31 bytes starting at the direction byte and +50 is left as it
// was; otherwise the 30 name bytes follow the direction byte and +50 is cleared.
int32_t parse_device_info(uint32_t record, uint32_t /*unused*/, uint32_t reply) {
    uint32_t source = reply + kPayloadOffset;
    store<uint32_t>(record + kFunction, reply_byte(source, 0) << 24 | reply_byte(source, 1) << 16 |
                                            reply_byte(source, 2) << 8 | reply_byte(source, 3));
    source += 4;
    for (uint32_t word = 0; word < 3; ++word) {
        source = copy_reply_bytes(record + kFunctionData + kFunctionDataBytes * word, source, kFunctionDataBytes);
    }
    source = copy_reply_bytes(record + kAreaCode, source, 1);

    const uint32_t direction = reply_byte(source, 0);
    if (load<int8_t>(record + kExpansionFlag) != 0) {
        store<uint8_t>(record + kDirectionA, direction & 3);
        store<uint8_t>(record + kDirectionB, (direction >> 2) & 3);
    } else {
        store<uint8_t>(record + kDirectionA, load<uint8_t>(kDirectionTable + (direction & 15)));
        store<uint8_t>(record + kDirectionB, 0);
    }

    if (load<uint32_t>(MapleContext::current().address() + kStatusMode) == kWideNameMode) {
        source = copy_reply_bytes(record + kProductName, source, kNameBytes + 1);
    } else {
        source = copy_reply_bytes(record + kProductName, source + 1, kNameBytes);
        store<uint8_t>(record + kNameEnd, 0);
    }
    store<uint8_t>(record + kNamePad, 0);
    source = copy_reply_bytes(record + kLicence, source, kLicenceBytes);
    store<uint8_t>(record + kLicenceEnd, 0);
    store<uint16_t>(record + kStandbyPower, static_cast<uint16_t>(reply_byte(source, 1) << 8 | reply_byte(source, 0)));
    store<uint16_t>(record + kMaximumPower, static_cast<uint16_t>(reply_byte(source, 3) << 8 | reply_byte(source, 2)));
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03E682, maple_parse_device_info, game::input::parse_device_info)
