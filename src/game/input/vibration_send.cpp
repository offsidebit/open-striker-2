// Starting a vibration: the parameter entries are packed into the vibration unit's condition bytes (four per entry)
// and sent to the unit with the vibration function code through the maple driver.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kUnitPresent = 0x0C036F2C;       // vibration_unit_present(unit) -> 1 for a vibration unit
constexpr uint32_t kUnitPresentStub = 0x0C024120;   // vibration_unit_present_stub(unit): jumps to it
constexpr uint32_t kSendParams = 0x0C037006;        // vibration_send_params(unit, entries, count)
constexpr uint32_t kMapleSend = 0x0C031338;         // maple_mpdrv_extra_call_checked(unit, function, data, count)
constexpr uint32_t kVibrationFunction = 0x100;
constexpr int32_t kNotVibrationUnit = -2, kSendFailed = -1;

// A parameter entry (8 bytes apart; the first five are used).
constexpr uint32_t kEntryBytes = 8;
constexpr uint32_t kEntryUnit = 0, kEntryFlags = 1, kEntryPower = 2, kEntryFrequency = 3, kEntryIncrement = 4;
constexpr uint32_t kDirectionBits = 0x88;   // entry flag bits copied into condition byte 1; either one marks a
                                            // continuous vibration (power taken as is, increment byte sent)

}  // namespace

// vibration_send_params: (unit, entries, count) -> 0, -2 when the unit is not a vibration unit, -1 when the maple
// send fails. For each entry: byte 0 = unit << 4 | flags bit 0; byte 1 = the power folded into bits 4..6 (positive)
// or 0..2 (negative, magnitude) with the flags' bits 0x88 - with neither flag bit set, a power of 1 becomes 2 and -1
// becomes -2 first; byte 2 = the frequency; byte 3 = the increment, or 0 without a flag bit. The condition bytes are
// built in the frame (64 bytes after the saved unit); the count is not bounded.
int32_t vibration_send_params(uint32_t unit, uint32_t entries, uint32_t count) {
    constexpr uint32_t kFrameBytes = 100;   // r14..r8, pr, then 68 bytes: the unit at +0, the condition bytes at +4
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], unit);
    if (call_game<int32_t>(kUnitPresent, unit) == 0) return kNotVibrationUnit;
    uint32_t out = frame[4];
    for (uint32_t index = 0; index < count; ++index) {
        const uint32_t unitByte = load<uint8_t>(entries + kEntryUnit);
        const int32_t flags = load<int8_t>(entries + kEntryFlags);
        store<uint8_t>(out++, static_cast<uint8_t>(unitByte << 4 | (flags & 1)));
        int32_t power = load<int8_t>(entries + kEntryPower);
        const bool continuous = (static_cast<uint8_t>(flags) & kDirectionBits) != 0;
        if (!continuous) {
            if (static_cast<int8_t>(power) == 1) power = 2;
            if (static_cast<int8_t>(power) == -1) power = -2;
        }
        const int32_t level = static_cast<int8_t>(power);
        uint32_t condition;
        if (level > 0)
            condition = (static_cast<uint32_t>(level) << 4) & 0x70;
        else if (level < 0)
            condition = (0u - static_cast<uint32_t>(level)) & 7;
        else
            condition = 0;
        condition |= static_cast<uint32_t>(flags) & kDirectionBits;
        store<uint8_t>(out++, static_cast<uint8_t>(condition));
        store<uint8_t>(out++, load<uint8_t>(entries + kEntryFrequency));
        store<uint8_t>(out++, continuous ? load<uint8_t>(entries + kEntryIncrement) : uint8_t{0});
        entries += kEntryBytes;
        if (index + 1 < count) loop_back_edge(0x0C037048);
    }
    const int32_t sent = call_game<int32_t>(kMapleSend, load<uint32_t>(frame[0]), kVibrationFunction, frame[4], count);
    return sent < 0 ? kSendFailed : 0;
}

// vibration_start: (unit, parameters) -> -2 when the unit is not a vibration unit, else vibration_send_params
// with one parameter entry (a tail call).
int32_t vibration_start(uint32_t unit, uint32_t parameters) {
    int32_t present;
    {
        GuestFrame frame(12);   // pr, then the two arguments, read back for the tail call
        store<uint32_t>(frame[0], unit);
        store<uint32_t>(frame[4], parameters);
        present = call_game<int32_t>(kUnitPresentStub, unit);
        unit = load<uint32_t>(frame[0]);
        parameters = load<uint32_t>(frame[4]);
    }
    if (present == 0) return kNotVibrationUnit;
    return tail_call_game<int32_t>(kSendParams, unit, parameters, 1u);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C037006, vibration_send_params, game::input::vibration_send_params)
VS2_GAME_FUNCTION(0x0C02418A, vibration_start, game::input::vibration_start)
