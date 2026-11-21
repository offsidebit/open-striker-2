// Maple receive path for units whose presence is reported by the port's bit masks: the connection state machine
// of one unit, driven by the attach / detach / present bits and by the reply to its device-information request.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kReadStatusWord = 0x0C03E450;   // maple_read_status_word(status, frame)
constexpr uint32_t kSwapWords = 0x0C05AB68;        // byte-swaps (address, word count) in place
constexpr uint32_t kParseDeviceInfo = 0x0C03E682;  // maple_parse_device_info(port, status, frame)
constexpr uint32_t kClearPortInfo = 0x0C03E7D8;    // maple_port_clear_info(port)

// The port's unit masks: one bit per unit.
constexpr uint32_t kMaskPresent = 0, kMaskAttached = 2, kMaskDetached = 3;

// Unit status record.
class UnitStatus : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int8_t current() const { return load<int8_t>(at(0)); }          // nonzero while the unit is connected
    void set_current(uint8_t v) const { store<uint8_t>(at(0), v); }
    int8_t attached() const { return load<int8_t>(at(2)); }         // set for the frame the unit appeared in
    void set_attached(uint8_t v) const { store<uint8_t>(at(2), v); }
    int8_t detached() const { return load<int8_t>(at(3)); }         // set for the frame the unit went away in
    void set_detached(uint8_t v) const { store<uint8_t>(at(3), v); }
    void set_mode(uint8_t v) const { store<uint8_t>(at(4), v); }
    int8_t request() const { return load<int8_t>(at(7)); }          // what the unit is waiting for
    uint8_t code() const { return load<uint8_t>(at(8)); }           // response code of the frame
    uint32_t retries() const { return load<uint32_t>(at(36)); }
    void set_retries(uint32_t v) const { store<uint32_t>(at(36), v); }
};
constexpr uint8_t kModeNone = 0, kModeWaiting = 1, kModeDetached = 4, kModeAbsent = 0xFF;
constexpr uint32_t kRequestDeviceInfo = 1, kRequestDetach = 4;
constexpr uint32_t kCodeDeviceInfo = 5;

// Context words.
constexpr uint32_t kRetryLimit = 0x10D8;           // device-information requests before giving up

// Frame words that are not byte-swapped.
constexpr int32_t kFrameNone = -1, kFrameEmpty = -256;

constexpr uint32_t kPortChanged = 16;              // byte of the port record

}  // namespace

// maple_update_unit_state: updates the status of the unit `unit_bit` of a port from the masks: an attach bit counts a
// device-information request (mode 1), a detach bit marks it detached (mode 4); a unit not present has mode 0xFF.
// A present unit waiting for its device information gets connected by the reply (code 5) or, after more retries
// than the context allows, gives up (mode 0xFF); a detach request ends in mode 0xFF too. A connected unit's frame is
// byte-swapped when the context asks for it; then the port's device information is parsed (attached) or cleared
// (detached). The fifth argument, on the stack, is the received frame. Returns 0.
int32_t update_unit_state(uint32_t unit_bit, uint32_t masks, uint32_t port, uint32_t status_address) {
    const uint32_t frame = stack_argument(0);
    GuestFrame stack(28);  // five saved registers, the return address and the spilled unit bit
    store<uint8_t>(stack[0], static_cast<uint8_t>(unit_bit));
    const UnitStatus status(status_address);
    call_game<void>(kReadStatusWord, status.address(), frame);
    status.set_attached(0);
    status.set_detached(0);

    const uint32_t bit = load<uint8_t>(stack[0]);
    if ((load<uint8_t>(masks + kMaskAttached) & bit) != 0) {
        status.set_mode(kModeWaiting);
        status.set_current(0);
        status.set_retries(status.retries() + 1);
    }
    if ((load<uint8_t>(masks + kMaskDetached) & bit) != 0) {
        status.set_mode(kModeDetached);
        status.set_current(0);
        status.set_detached(1);
        status.set_retries(0);
    }

    const auto give_up = [&status] {
        status.set_current(0);
        status.set_mode(kModeAbsent);
        status.set_retries(0);
    };
    if ((load<uint8_t>(masks + kMaskPresent) & bit) == 0) {
        status.set_mode(kModeAbsent);
        status.set_current(0);
    } else if (status.request() == 0) {
        if (status.current() != 0) status.set_mode(kModeNone);
    } else if (static_cast<uint8_t>(status.request()) == kRequestDeviceInfo) {
        if (status.code() == kCodeDeviceInfo) {
            status.set_attached(1);
            status.set_current(1);
            status.set_mode(kModeNone);
        } else {
            status.set_retries(status.retries() + 1);
            const uint32_t limit = load<uint32_t>(MapleContext::current().address() + kRetryLimit);
            if (status.retries() > limit) {
                give_up();
            } else {
                status.set_mode(kModeWaiting);
            }
        }
    } else if (static_cast<uint8_t>(status.request()) == kRequestDetach) {
        status.set_detached(1);
        give_up();
    } else if (status.request() != 0) {
        status.set_mode(kModeNone);
    }

    if (status.current() != 0 && status.request() != 0 &&
        MapleContext::current().byte_order_flag() == 1) {
        const int32_t word = load<int32_t>(frame);
        if (word != kFrameNone && word != kFrameEmpty) {
            // The frame's first byte is its length in words, not counting the header word.
            call_game<void>(kSwapWords, frame, static_cast<uint32_t>(load<uint8_t>(frame)) + 1);
        }
    }
    if (status.attached() != 0) {
        store<uint8_t>(port + kPortChanged, 0);
        call_game<void>(kParseDeviceInfo, port, status.address(), frame);
    }
    if (status.detached() != 0) {
        store<uint8_t>(port + kPortChanged, 0);
        call_game<void>(kClearPortInfo, port);
    }
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03E550, maple_update_unit_state, game::input::update_unit_state)
