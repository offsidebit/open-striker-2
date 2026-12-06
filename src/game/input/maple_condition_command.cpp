// Sending Maple command 14 (set condition) with a single condition word: the plain send, the send under the
// driver's lock byte, and the variant that runs the service poll afterwards when the context asks for it.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kSendCommand = 0x0C03DCF8;     // maple_send_command(port, code, argument pointer, count, two stack words)
constexpr uint32_t kReportError = 0x0C03D820;     // report(format on the stack, ...)
constexpr uint32_t kSendLocked = 0x0C03EC08;      // maple_frame_wait_retry
constexpr uint32_t kSendCondition = 0x0C03EC44;   // maple_wait_flag_clear
constexpr uint32_t kServicePoll = 0x0C030EEC;     // maple_service_poll
constexpr uint32_t kLockHolder = 0x0C052610;      // word: address of the driver's lock byte
constexpr uint32_t kLockMessage = 0x0C12A844;     // "***FATAL ERROR:Cannot get semaphore!"
constexpr uint32_t kCommandSetCondition = 14;
constexpr int32_t kErrorLockBusy = -2;

}  // namespace

// maple_wait_flag_clear @0C03EC44: (port, condition, a, b). Sends command 14 to `port` with one argument word,
// `condition` (kept in a local), and `a` and `b` as the two stack words; returns what maple_send_command returns.
uint32_t maple_send_condition(uint32_t port, uint32_t condition, uint32_t a, uint32_t b) {
    GuestFrame frame(16);   // pr and three locals: condition, a, b
    store<uint32_t>(frame[4], a);
    store<uint32_t>(frame[8], b);
    store<uint32_t>(frame[0], condition);
    const PushedWords words{load<uint32_t>(frame[8]), load<uint32_t>(frame[4])};
    return call_game<uint32_t>(kSendCommand, port, kCommandSetCondition, frame[0], 1u);
}

// maple_frame_wait_retry @0C03EC08: maple_send_condition under the driver's lock byte (test-and-set of bit 7,
// cleared afterwards). When the lock is already taken, reports the fatal message and returns -2.
uint32_t maple_send_condition_locked(uint32_t port, uint32_t condition, uint32_t a, uint32_t b) {
    GuestFrame frame(4);   // pr
    const uint32_t lock = load<uint32_t>(kLockHolder);
    const uint8_t previous = load<uint8_t>(lock);
    store<uint8_t>(lock, previous | 0x80);
    if (previous != 0) {
        const PushedWords message{kLockMessage};
        call_game(kReportError);
        return static_cast<uint32_t>(kErrorLockBusy);
    }
    const uint32_t result = call_game<uint32_t>(kSendCondition, port, condition, a, b);
    store<uint8_t>(load<uint32_t>(kLockHolder), 0);
    return result;
}

// maple_mpdrv_extra_call_checked @0C031338: maple_send_condition_locked, then the service poll when the context's
// poll-pending word is set; returns the send's result.
uint32_t maple_send_condition_and_poll(uint32_t port, uint32_t condition, uint32_t a, uint32_t b) {
    GuestFrame frame(8);   // pr and the result
    store<uint32_t>(frame[0], call_game<uint32_t>(kSendLocked, port, condition, a, b));
    if (MapleContext::current().poll_pending() != 0) call_game(kServicePoll);
    return load<uint32_t>(frame[0]);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03EC44, maple_wait_flag_clear, game::input::maple_send_condition)
VS2_GAME_FUNCTION(0x0C03EC08, maple_frame_wait_retry, game::input::maple_send_condition_locked)
VS2_GAME_FUNCTION(0x0C031338, maple_mpdrv_extra_call_checked, game::input::maple_send_condition_and_poll)
