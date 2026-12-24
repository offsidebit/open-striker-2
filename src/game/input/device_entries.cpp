// Access to the device tables of device_bus.cpp for the rest of the game, and the set-up of the pads.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/device_bus.h"
#include "input/functions.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kUnitCopies = 0x0C1B1A58, kUnitCopyBytes = 24;
constexpr uint32_t kAnsweredTag = 32, kChanged = 12, kChangeSeen = 13;   // of a DeviceUnit

// The pads, one record per unit.
constexpr uint32_t kPadMode = 0x0C1B24EC;        // word: the polarity of the button words
constexpr uint32_t kPads = 0x0C1B1FAC, kPadBytes = 52, kPadInformation = 48;
constexpr uint32_t kPadResults = 0x0C1B248C;     // word per unit
constexpr uint32_t kTriggerHeldA = 0x0C1B24F2, kTriggerHeldB = 0x0C1B250A;   // byte per unit
constexpr uint32_t kTriggerReleased = 0x0C1B24F0, kTriggerPressed = 0x0C1B24F1;
constexpr uint8_t kReleasedLevel = 192, kPressedLevel = 160;

}  // namespace

// The published copy of a unit's state (24 bytes).
uint32_t shadow_port_entry(uint32_t unit) { return kUnitCopies + kUnitCopyBytes * unit; }

// The unit's state (DeviceUnit) and its device information.
uint32_t device_entry(uint32_t unit) { return device_unit_address(unit); }
uint32_t request_entry(uint32_t unit) { return device_info_address(0) + multiply_32(unit, kInformationBytes); }

// Whether the answer to the command with tag `tag` has arrived.
uint32_t device_entry_word32_equals(uint32_t unit, uint32_t tag) {
    return load<uint32_t>(device_unit_address(unit) + kAnsweredTag) == tag ? 1 : 0;
}

// Whether the unit's device appeared or went away since device_entry_byte13_set.
uint32_t device_entry_byte12_get(uint32_t unit) { return load<uint8_t>(device_unit_address(unit) + kChanged); }

uint32_t device_entry_byte13_set(uint32_t unit) {
    store<uint8_t>(device_unit_address(unit) + kChangeSeen, 1);
    return 1;
}

// Clears the pads, starts the devices (device_bus.cpp) and lets interrupts in.
void devices_start(uint32_t argument) {
    constexpr uint32_t kArgument = 0x0C3623D8;
    constexpr uint32_t kAnswers = 0x0C285CC0;              // 48 kilobytes of the game's memory set aside for this
    constexpr int16_t kVblankEvent = 2304, kAnswersEvent = 2560;
    constexpr uint32_t kVblankHandler = 0x0C0308BC, kAnswersHandler = 0x0C0308FE;
    constexpr uint32_t kPriorities = 0x0C12A570, kHandles = 0x0C1B19C8;
    constexpr uint32_t kMasked = 0xE0;
    store<uint32_t>(kArgument, argument);
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kInterruptMaskBits) | kMasked);
    store<uint32_t>(kPadMode, 0);
    device_bus_start(kAnswers);
    store<uint32_t>(kHandles, call::irq_enable_source(kVblankEvent, kVblankHandler, load<uint32_t>(kPriorities), 0u));
    store<uint32_t>(kHandles + 4,
                    call::irq_enable_source(kAnswersEvent, kAnswersHandler, load<uint32_t>(kPriorities + 4), 0u));
    for (uint32_t unit = 0; unit < kDeviceUnits; ++unit) {
        const uint32_t pad = kPads + kPadBytes * unit;
        for (uint32_t i = 0; i < kPadBytes; i += 4) store<uint32_t>(pad + i, 0);
        store<uint32_t>(pad + kPadInformation, device_info_address(unit));
        call::maple_fill_pad_status(pad);
        store<uint32_t>(kPadResults + 4 * unit, 0);
        store<uint8_t>(kTriggerHeldA + unit, 0);
        store<uint8_t>(kTriggerHeldB + unit, 0);
    }
    store<uint8_t>(kTriggerReleased, kReleasedLevel);
    store<uint8_t>(kTriggerPressed, kPressedLevel);
    set_sr(&g_cpu, get_sr(&g_cpu) & ~kInterruptMaskBits);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C0310EE, maple_get_port_entry, game::input::shadow_port_entry)
VS2_GAME_FUNCTION(0x0C03D868, maple_get_device_entry, game::input::device_entry)
VS2_GAME_FUNCTION(0x0C03D87A, maple_get_request_entry, game::input::request_entry)
VS2_GAME_FUNCTION(0x0C03D8D0, maple_device_entry_word32_equals, game::input::device_entry_word32_equals)
VS2_GAME_FUNCTION(0x0C03D8F4, maple_device_entry_byte12_get, game::input::device_entry_byte12_get)
VS2_GAME_FUNCTION(0x0C03D904, maple_device_entry_byte13_set, game::input::device_entry_byte13_set)
VS2_DEVICE_FUNCTION(0x0C1232C0, maple_tables_reset_masked, game::input::devices_start)
