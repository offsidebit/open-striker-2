// The controllers and the memory card as the game sees them: four ports of six units each (the device in the port and
// its five expansion sockets), asked once a frame. The rest of the game reads the unit entries, the device information
// and the answers through input/ports.cpp and input/device_entries.cpp.
#pragma once
#include <cstdint>

namespace vs2::game::input {

constexpr uint32_t kDeviceContext = 0x0C1BF0C8;   // the tables below
constexpr uint32_t kDeviceUnits = 24, kUnitsPerPort = 6;

// The state of one unit, updated when a frame's answers arrive.
struct DeviceUnit {
    int8_t present = 0, wasPresent = 0;
    int8_t appeared = 0, gone = 0;        // for the frame it happened in
    uint8_t request = 0, lastRequest = 0;    // what to ask the unit every frame: 0 nothing
    int8_t queued = 0, sent = 0;          // the command waiting for the next frame, and the one being answered
    uint8_t answerHeader[4] = {};         // the answer's code, receiver, sender and length in words
    int8_t changed = 0, changeSeen = 0;   // whether it appeared or went away since the game last looked
    uint8_t unused[2] = {};
    uint32_t answer = 0;                  // address of the last answer
    uint32_t error = 0;
    uint32_t queuedTag = 0, sentTag = 0, answeredTag = 0;   // which command: the game waits for its answer by tag
    uint32_t attempts = 0;                // requests for the device information without a usable answer
    uint32_t unused40 = 0;
};
static_assert(sizeof(DeviceUnit) == 44);

constexpr uint32_t device_unit_address(uint32_t unit) { return kDeviceContext + 40 + 44 * unit; }
constexpr uint32_t kInformationBytes = 120;
constexpr uint32_t device_info_address(uint32_t unit) { return kDeviceContext + 1100 + kInformationBytes * unit; }

// Clears the tables and starts asking the ports. The answers go to 48 kilobytes at `answers`.
void device_bus_start(uint32_t answers);

}  // namespace vs2::game::input
