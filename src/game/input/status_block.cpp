// Controller status block parsing: turns the raw 8-byte status of a port
// into the button word and the stick/trigger values of the pad record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kThresholdHigh = 0x0C1B24F0;     // byte: trigger value at or above which the trigger counts as released
constexpr uint32_t kThresholdLow = 0x0C1B24F1;      // byte: trigger value at or below which it counts as pressed
constexpr uint32_t kHysteresisFirst = 0x0C1B24F2;   // byte per port: first trigger was above the high threshold
constexpr uint32_t kHysteresisSecond = 0x0C1B250A;  // byte per port: same for the second trigger
constexpr uint32_t kPadModeFlag = 0x0C1B24EC;       // word: zero inverts the whole button word

constexpr uint32_t kButtonsBaseline = 0xFFFF0000;   // upper half of the button word is always set
constexpr uint32_t kFirstTriggerBit = 0x00020000;
constexpr uint32_t kSecondTriggerBit = 0x00010000;

// Input record (a port's decoded state).
constexpr int kAnalogCount = 6;
constexpr uint32_t kFeatureBits[kAnalogCount] = {0x00010000, 0x00020000, 0x00040000,
                                                 0x00080000, 0x00100000, 0x00200000};
constexpr int32_t kStickCenter = 128;

// Sign-extended byte as the original loads it (and then compares unsigned).
uint32_t signed_byte(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
}

// Updates one trigger bit of the button word with hysteresis. `value` is the
// trigger byte; `flag_address` remembers whether it was last seen above the
// high threshold.
uint32_t update_trigger(uint32_t buttons, uint32_t bit, uint32_t value, uint32_t flag_address) {
    if (value >= signed_byte(kThresholdHigh)) {
        store<uint8_t>(flag_address, 1);
        return buttons & ~bit;
    }
    if (value > signed_byte(kThresholdLow)) {
        if (load<int8_t>(flag_address) != 0) buttons &= ~bit;
        return buttons;
    }
    store<uint8_t>(flag_address, 0);
    return buttons | bit;
}

}  // namespace

// `status` points at a record whose word +8 is the address of the raw
// status block; its bytes 0/1 are the button bytes, 2/3 the two triggers,
// 4..7 the stick axes. `port` indexes the per-port trigger memory.
void parse_status_block(uint32_t record_address, uint32_t status, uint32_t port) {
    const PadInputRecord record(record_address);
    const uint32_t block = load<uint32_t>(status + 8) + 8;
    uint32_t buttons = kButtonsBaseline | (static_cast<uint32_t>(load<uint8_t>(block + 1)) << 8) | load<uint8_t>(block);
    const uint32_t second_trigger = block + 2;
    const uint32_t first_trigger = block + 3;

    buttons = update_trigger(buttons, kFirstTriggerBit, signed_byte(first_trigger), kHysteresisFirst + port);
    buttons = update_trigger(buttons, kSecondTriggerBit, signed_byte(second_trigger), kHysteresisSecond + port);
    if (load<uint32_t>(kPadModeFlag) == 0) buttons = ~buttons;
    record.set_buttons(buttons);

    // Analog values: triggers as 0..255, sticks centred on 128.
    for (int i = 0; i < kAnalogCount; ++i) {
        int32_t value = 0;
        if ((record.features() & kFeatureBits[i]) != 0) {
            value = load<uint8_t>(block + 2 + static_cast<uint32_t>(i));
            if (i >= 2) value -= kStickCenter;
        }
        record.set_analog(static_cast<uint32_t>(i), static_cast<uint16_t>(value));
    }
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C031F02, pad_parse_status_block, game::input::parse_status_block)
