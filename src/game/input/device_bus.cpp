// The controllers and the memory card (device_bus.h). Every vertical blank the commands of the frame are answered with
// what the pads and the card hold at that moment (g_pads, hw/memory_card.h); the game sees the answers a little later,
// when the "answers arrived" interrupt comes, which also runs the game's vertical-blank callbacks.
//
// The original drives a serial bus (Maple) here: command lists and answers moved by DMA, time-outs, a lock and error
// counters. None of that has a counterpart in the host.
#include "input/device_bus.h"

#include <cstring>
#include <vector>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "dc.h"
#include "memory_card.h"
#include "input/functions.h"

namespace vs2::game::input {
namespace {

// Commands, which are also what a unit's `request` asks for.
constexpr uint32_t kGetInfo = 1, kGetInfoLong = 2, kReset = 3, kShutDown = 4, kGetCondition = 9;
constexpr uint32_t kGetMediaInfo = 10, kReadBlock = 11, kWriteBlock = 12, kGetLastError = 13, kSetCondition = 14;
constexpr uint8_t kRequestNone = 0, kRequestNoDevice = 0xFF;

// Answer codes.
constexpr uint32_t kAnswerInfo = 5, kAnswerDone = 7, kAnswerData = 8, kAnswerFileError = 0xFC, kAnswerUnsupported = 0xFE;
constexpr uint32_t kNoAnswer = 0xFFFFFFFF, kEmptyAnswer = 0xFFFFFF00;

constexpr uint32_t kControllerFunction = 1, kStorageFunction = 2;
constexpr uint32_t kUnitBusy = 0xFFFFFFFF;

constexpr uint32_t kPortStates = kDeviceContext + 4;             // 8 bytes per port
constexpr uint32_t kContextPointer = 0x0C1C01C4;
constexpr uint32_t kUnitCopies = 0x0C1B1A58;                     // 24 bytes per unit
constexpr uint32_t kVblankCallbacks = 0x0C1B19D8;                // 32 words: functions run after the answers
constexpr uint32_t kVblankCallbackCount = 32;
constexpr uint32_t kAnswerBytes = 1024, kAnswerBank = kDeviceUnits * kAnswerBytes;   // two banks, used in turn
constexpr uint32_t kMissedAnswerLimit = 5, kInfoAttemptLimit = 10;

// The units plugged into a port: a bit per expansion socket.
struct PortState {
    int8_t units = 0, before = 0, added = 0, removed = 0;
    uint32_t missedAnswers = 0;
};
static_assert(sizeof(PortState) == 8);

struct Command {
    uint32_t unit, code;
    uint32_t function, location;    // the card's commands
    std::vector<uint8_t> data;      // the bytes to write
};

uint32_t g_answers = 0;             // address of the answer banks; 0 before the start
uint32_t g_bank = 0;                // the bank the next commands are answered in
uint32_t g_nextTag = 1;
bool g_waiting = false;             // commands were answered and the game has not been told
std::vector<Command> g_commands;

uint32_t answer_address(uint32_t bank, uint32_t unit) { return g_answers + bank * kAnswerBank + unit * kAnswerBytes; }

// Writes an answer: a header word, then data.
class Answer {
public:
    explicit Answer(uint32_t address) : start_(address), at_(address + 4) {}
    void word(uint32_t v) { store<uint32_t>(at_, v), at_ += 4; }
    void half(uint32_t v) { store<uint16_t>(at_, static_cast<uint16_t>(v)), at_ += 2; }
    void byte(uint32_t v) { store<uint8_t>(at_, static_cast<uint8_t>(v)), at_ += 1; }
    void bytes(const uint8_t* data, uint32_t count) {
        for (uint32_t i = 0; i < count; ++i) byte(data[i]);
    }
    void text(const char* text) {
        while (*text) byte(static_cast<uint8_t>(*text++));
    }
    // `sender` is the unit's address on its port, `receiver` the port's.
    void finish(uint32_t code, uint32_t receiver, uint32_t sender) {
        store<uint32_t>(start_, code | receiver << 8 | sender << 16 | (at_ - start_ - 4) / 4 << 24);
    }

private:
    uint32_t start_, at_;
};

void device_information(Answer& answer, uint32_t functions, const uint32_t (&data)[3], const char* name,
                        uint32_t standbyPower, uint32_t maximumPower) {
    answer.word(functions);
    for (const uint32_t word : data) answer.word(word);
    answer.byte(0xFF);   // every region
    answer.byte(0);      // connection direction
    answer.text(name);
    answer.text("Produced By or Under License From SEGA ENTERPRISES,LTD.     ");
    answer.half(standbyPower);
    answer.half(maximumPower);
}

void answer_controller(const Command& command, uint32_t port, uint32_t address) {
    const uint32_t receiver = port << 6;
    const uint32_t sender = receiver | 0x20 | (port == 0 ? 1 : 0);   // with a bit for the card in port A
    Answer answer(address);
    switch (command.code) {
        case kGetInfo:
        case kGetInfoLong:
            device_information(answer, 0x01000000, {0xFE060F00, 0, 0}, "Dreamcast Controller          ", 0x01AE, 0x01F4);
            return answer.finish(kAnswerInfo, receiver, sender);
        case kGetCondition: {
            const PadState& pad = g_pads[port];
            answer.word(kControllerFunction << 24);
            answer.half(pad.buttons);
            answer.byte(pad.trigger[0]);
            answer.byte(pad.trigger[1]);
            answer.byte(pad.axis[0]);
            answer.byte(pad.axis[1]);
            answer.half(0x8080);   // the second stick, centred
            return answer.finish(kAnswerData, receiver, sender);
        }
        case kReset:
        case kShutDown: return answer.finish(kAnswerDone, receiver, sender);
        default: return answer.finish(kAnswerUnsupported, receiver, sender);
    }
}

void answer_card(const Command& command, uint32_t address) {
    constexpr uint32_t kReceiver = 0, kSender = 1;
    const uint32_t block = command.location & 0xFFFF, phase = command.location >> 16 & 0xFF;
    const bool storage = command.function == kStorageFunction;
    Answer answer(address);
    switch (command.code) {
        case kGetInfo:
        case kGetInfoLong:   // storage, screen and clock
            device_information(answer, 0x0E000000, {0x403F7E7E, 0x00100500, 0x00410F00},
                               "Visual Memory                 ", 0x007C, 0x0082);
            return answer.finish(kAnswerInfo, kReceiver, kSender);
        case kReset:
        case kShutDown: return answer.finish(kAnswerDone, kReceiver, kSender);
        case kGetCondition:
            answer.word(0);
            answer.word(0);
            return answer.finish(kAnswerData, kReceiver, kSender);
        case kGetMediaInfo: {
            if (!storage) return answer.finish(kAnswerDone, kReceiver, kSender);
            uint8_t info[kCardMediaInfoBytes];
            card_media_info(info);
            answer.word(kStorageFunction << 24);
            answer.bytes(info, sizeof info);
            return answer.finish(kAnswerData, kReceiver, kSender);
        }
        case kReadBlock: {
            uint8_t data[kCardBlockBytes];
            if (!storage || !card_read_block(block, data)) return answer.finish(kAnswerFileError, kReceiver, kSender);
            answer.word(kStorageFunction << 24);
            answer.word(__builtin_bswap32(command.location));
            answer.bytes(data, sizeof data);
            return answer.finish(kAnswerData, kReceiver, kSender);
        }
        case kWriteBlock:    // a picture for the card's screen is accepted and not shown
            if (storage) card_write(block, phase, command.data.data(), static_cast<uint32_t>(command.data.size()));
            return answer.finish(kAnswerDone, kReceiver, kSender);
        case kGetLastError:  // the end of a block's writes
            vmu_flush();
            return answer.finish(kAnswerDone, kReceiver, kSender);
        default: return answer.finish(kAnswerUnsupported, kReceiver, kSender);
    }
}

void answer_command(const Command& command) {
    const uint32_t port = command.unit / kUnitsPerPort, socket = command.unit % kUnitsPerPort;
    const uint32_t address = answer_address(g_bank, command.unit);
    if (port == 0 && socket == 1)
        answer_card(command, address);
    else if (socket == 0 && (port == 0 || (port == 1 && g_pads[1].connected)))
        answer_controller(command, port, address);
    else
        store<uint32_t>(address, kNoAnswer);
}

// Queues `command` for the next frame. Returns the tag its answer will carry, or -1 while the unit has another one.
uint32_t send(Command command) {
    ++g_hwOpaqueAccesses;   // the queue is not in the game's memory: the checker cannot replay the caller
    const uint32_t address = device_unit_address(command.unit);
    DeviceUnit unit = abi::load_value<DeviceUnit>(address);
    if (unit.queued != 0) return kUnitBusy;
    unit.queued = static_cast<int8_t>(command.code);
    unit.queuedTag = g_nextTag;
    g_nextTag = g_nextTag == 0x7FFFFFFF ? 1 : g_nextTag + 1;
    abi::store_value(address, unit);
    g_commands.push_back(std::move(command));
    return unit.queuedTag;
}

// The part of the unit states the game reads outside this file.
void publish_units() {
    for (uint32_t i = 0; i < kDeviceUnits; ++i) {
        const uint32_t unit = device_unit_address(i), copy = kUnitCopies + 24 * i;
        store<uint32_t>(copy, load<uint32_t>(unit));             // present ... gone
        store<uint32_t>(copy + 4, load<uint32_t>(unit + 8));     // the answer's header
        store<uint32_t>(copy + 8, load<uint32_t>(unit + 16));    // the answer
        store<uint32_t>(copy + 12, load<uint32_t>(unit + 20));
    }
}

// The device information of a unit without a device.
void clear_information(uint32_t info) {
    constexpr uint32_t kInfoWords = 30, kName = 20, kNameBytes = 31;
    for (uint32_t i = 0; i < kInfoWords; ++i) store<uint32_t>(info + 4 * i, 0);
    constexpr char kNone[] = "(none)";
    for (uint32_t i = 0; i < kNameBytes; ++i) store<uint8_t>(info + kName + i, i < sizeof kNone - 1 ? kNone[i] : ' ');
}

// Fills a unit's device information from the answer to kGetInfo.
void read_information(uint32_t info, uint32_t answer, bool controller) {
    constexpr uint32_t kDirections = 0x0C18AB40;   // byte per value of the direction's low four bits
    const uint32_t data = answer + 4;
    const auto copy = [&](uint32_t to, uint32_t from, uint32_t count) {
        for (uint32_t i = 0; i < count; ++i) store<uint8_t>(info + to + i, load<uint8_t>(data + from + i));
    };
    store<uint32_t>(info, __builtin_bswap32(load<uint32_t>(data)));   // the functions
    copy(4, 4, 12);                                                   // their three words
    store<uint8_t>(info + 16, controller ? 1 : 0);
    copy(17, 16, 1);                                                  // region
    const uint32_t direction = load<uint8_t>(data + 17);
    store<uint8_t>(info + 18, controller ? direction & 3 : load<uint8_t>(kDirections + (direction & 15)));
    store<uint8_t>(info + 19, controller ? direction >> 2 & 3 : 0);
    copy(20, 18, 30);                                                 // name
    store<uint16_t>(info + 50, 0);
    copy(52, 48, 60);                                                 // licence
    store<uint8_t>(info + 112, 0);
    copy(116, 108, 4);                                                // power
}

// The units plugged into a port, from the sender address of its controller's answer. A few missing answers in a row
// are forgiven.
void update_port(uint32_t port, uint32_t answer) {
    const uint32_t address = kPortStates + sizeof(PortState) * port;
    PortState state = abi::load_value<PortState>(address);
    const uint32_t header = load<uint32_t>(answer);
    const bool missing = header == kNoAnswer || header == kEmptyAnswer;
    state.missedAnswers = missing ? state.missedAnswers + 1 : 0;
    if (!missing || state.missedAnswers > kMissedAnswerLimit) {
        state.before = state.units;
        state.units = missing ? int8_t{0} : static_cast<int8_t>(header >> 16);
        state.added = static_cast<int8_t>(state.units & ~state.before);
        state.removed = static_cast<int8_t>(state.before & ~state.units);
    }
    abi::store_value(address, state);
}

// The device in a port is there while it answers.
void update_controller(DeviceUnit& unit, uint32_t info) {
    const uint8_t code = unit.answerHeader[0];
    if (unit.sent == static_cast<int8_t>(kGetInfo))
        unit.present = code == kAnswerInfo ? 1 : 0;
    else
        unit.present = code == 0 || code == 0xFF ? 0 : 1;
    unit.appeared = static_cast<int8_t>(unit.present & ~unit.wasPresent);
    unit.gone = static_cast<int8_t>(unit.wasPresent & ~unit.present);
    unit.request = unit.present != 0 ? kGetCondition : kGetInfo;
    if (unit.appeared != 0) read_information(info, unit.answer, true);
    if (unit.gone != 0) clear_information(info);
}

// A device in an expansion socket is announced by its port, then asked for its information until it answers.
void update_expansion(DeviceUnit& unit, uint32_t info, const PortState& port, uint32_t socketBit) {
    unit.appeared = unit.gone = 0;
    const auto give_up = [&unit] {
        unit.present = 0;
        unit.request = kRequestNoDevice;
        unit.attempts = 0;
    };
    if ((port.added & socketBit) != 0) {
        unit.request = kGetInfo;
        unit.present = 0;
        ++unit.attempts;
    }
    if ((port.removed & socketBit) != 0) {
        unit.request = kShutDown;
        unit.present = 0;
        unit.gone = 1;
        unit.attempts = 0;
    }
    if ((port.units & socketBit) == 0) {
        unit.request = kRequestNoDevice;
        unit.present = 0;
    } else if (unit.sent == 0) {
        if (unit.present != 0) unit.request = kRequestNone;
    } else if (unit.sent == static_cast<int8_t>(kGetInfo)) {
        if (unit.answerHeader[0] == kAnswerInfo) {
            unit.appeared = unit.present = 1;
            unit.request = kRequestNone;
        } else if (++unit.attempts > kInfoAttemptLimit) {
            give_up();
        } else {
            unit.request = kGetInfo;
        }
    } else if (unit.sent == static_cast<int8_t>(kShutDown)) {
        unit.gone = 1;
        give_up();
    } else {
        unit.request = kRequestNone;
    }
    if (unit.appeared != 0) read_information(info, unit.answer, false);
    if (unit.gone != 0) clear_information(info);
}

void receive_unit(uint32_t index, const PortState& port, uint32_t bank) {
    const uint32_t address = device_unit_address(index), info = device_info_address(index);
    const uint32_t answer = answer_address(bank, index), socket = index % kUnitsPerPort;
    DeviceUnit unit = abi::load_value<DeviceUnit>(address);
    const uint32_t lastAnswer = unit.answer;
    unit.wasPresent = unit.present;
    unit.lastRequest = unit.request;
    if (unit.sentTag != 0) {
        unit.answeredTag = unit.sentTag;
        unit.sentTag = 0;
    }
    const uint32_t header = load<uint32_t>(answer);
    std::memcpy(unit.answerHeader, &header, sizeof header);
    const uint8_t code = unit.answerHeader[0];
    unit.error = code == 0xFF ? 0xFFFFFFFF : code < 0xE0 ? 0 : load<uint32_t>(answer + 4);

    unit.answer = answer;
    if (socket == 0)
        update_controller(unit, info);
    else
        update_expansion(unit, info, port, 1u << (socket - 1));
    if (unit.sent == 0) unit.answer = lastAnswer;   // nothing was asked: the bank holds an old answer
    if (unit.changeSeen != 0) unit.changed = unit.changeSeen = 0;
    unit.changed = static_cast<int8_t>(unit.changed | unit.appeared | unit.gone);
    abi::store_value(address, unit);
}

void receive_answers() {
    if (!g_waiting) return;
    g_waiting = false;
    const uint32_t bank = 1 - g_bank;
    for (uint32_t port = 0; port < kDeviceUnits / kUnitsPerPort; ++port) {
        const uint32_t first = port * kUnitsPerPort;
        update_port(port, answer_address(bank, first));
        const PortState state = abi::load_value<PortState>(kPortStates + sizeof(PortState) * port);
        for (uint32_t socket = 0; socket < kUnitsPerPort; ++socket) receive_unit(first + socket, state, bank);
    }
    publish_units();
}

}  // namespace

void device_bus_start(uint32_t answers) {
    store<uint32_t>(kContextPointer, kDeviceContext);
    for (uint32_t port = 0; port < kDeviceUnits / kUnitsPerPort; ++port)
        abi::store_value(kPortStates + sizeof(PortState) * port, PortState{});
    for (uint32_t unit = 0; unit < kDeviceUnits; ++unit) {
        abi::store_value(device_unit_address(unit), DeviceUnit{});
        clear_information(device_info_address(unit));
    }
    for (uint32_t i = 0; i < kVblankCallbackCount; ++i) store<uint32_t>(kVblankCallbacks + 4 * i, 0);
    g_answers = answers | 0xA0000000;
    g_bank = 0;
    g_nextTag = 1;
    g_waiting = false;
    g_commands.clear();
    for (uint32_t port = 0; port < kDeviceUnits / kUnitsPerPort; ++port) send({port * kUnitsPerPort, kGetInfo, 0, 0, {}});
    publish_units();
}

// The vertical blank: answers the commands of the frame, those the units ask for by themselves included.
void device_bus_vblank() {
    if (g_answers == 0) return;
    if (g_waiting) return receive_answers();   // the interrupt could not be taken for a whole frame
    for (uint32_t i = 0; i < kDeviceUnits; ++i) {
        const DeviceUnit unit = abi::load_value<DeviceUnit>(device_unit_address(i));
        const uint32_t request = unit.request;
        if (unit.queued == 0 && ((request >= kGetInfo && request <= kShutDown) || request == kGetCondition))
            send({i, request, 0, 0, {}});
    }
    for (const Command& command : g_commands) answer_command(command);
    g_commands.clear();
    g_bank = 1 - g_bank;
    for (uint32_t i = 0; i < kDeviceUnits; ++i) {
        DeviceUnit unit = abi::load_value<DeviceUnit>(device_unit_address(i));
        unit.sent = unit.queued;
        unit.queued = 0;
        unit.sentTag = unit.queuedTag;
        unit.queuedTag = 0;
        abi::store_value(device_unit_address(i), unit);
    }
    g_waiting = true;
    publish_units();
    schedule_device_answers();
}

// The answers of the frame arrived. Runs with every interrupt masked; the exception return restores the level.
void device_bus_answers_arrived() {
    constexpr uint32_t kInterruptStatus = 0xA05F6900, kAnswersArrived = 0x1000;
    bus::store<uint32_t>(kInterruptStatus, kAnswersArrived);
    set_sr(&g_cpu, get_sr(&g_cpu) | kInterruptMaskBits);
    receive_answers();
    for (uint32_t i = 0; i < kVblankCallbackCount; ++i) {
        const uint32_t callback = load<uint32_t>(kVblankCallbacks + 4 * i);
        if (callback != 0) call_game(callback);
    }
}

// The memory card's commands. Each returns the tag of its answer, or -1 while the unit is busy.
uint32_t card_get_media_info(uint32_t unit, uint32_t function, uint32_t /*partition*/) {
    return send({unit, kGetMediaInfo, function, 0, {}});
}

uint32_t card_read(uint32_t unit, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    return send({unit, kReadBlock, function, partition << 24 | phase << 16 | block, {}});
}

uint32_t card_write_phase(uint32_t unit, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                          uint32_t data, uint32_t dataWords) {
    std::vector<uint8_t> bytes(4 * dataWords);
    for (uint32_t i = 0; i < bytes.size(); ++i) bytes[i] = load<uint8_t>(data + i);
    return send({unit, kWriteBlock, function, partition << 24 | phase << 16 | block, std::move(bytes)});
}

uint32_t card_get_last_error(uint32_t unit, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    return send({unit, kGetLastError, function, partition << 24 | phase << 16 | block, {}});
}

// Sets the state of a device, such as a vibration unit's motor. No device here takes it.
uint32_t device_set_condition(uint32_t unit, uint32_t function, uint32_t /*data*/, uint32_t /*dataWords*/) {
    return send({unit, kSetCondition, function, 0, {}});
}

}  // namespace vs2::game::input

VS2_DEVICE_FUNCTION(0x0C0308BC, maple_vblank_handler, game::input::device_bus_vblank)
VS2_DEVICE_FUNCTION(0x0C0308FE, sys_run_vblank_callbacks, game::input::device_bus_answers_arrived)
VS2_DEVICE_FUNCTION(0x0C03121A, maple_cmd_getminfo_poll, game::input::card_get_media_info)
VS2_DEVICE_FUNCTION(0x0C031260, maple_block_read_and_poll, game::input::card_read)
VS2_DEVICE_FUNCTION(0x0C03128C, maple_block_write_and_poll, game::input::card_write_phase)
VS2_DEVICE_FUNCTION(0x0C0312C0, maple_get_last_error_and_poll, game::input::card_get_last_error)
VS2_DEVICE_FUNCTION(0x0C031338, maple_mpdrv_extra_call_checked, game::input::device_set_condition)
