// Querying a controller before its status block is parsed: the capability word from the SDK's controller info and
// the device's status pointer go into the pad status record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kGetControllerInfo = 0x0C03140A;  // kdDevGetControllerInfo(info out, device) -> negative on error
constexpr uint32_t kPadOpDispatch = 0x0C0316F2;      // pad_op_dispatch(op) -> handler result
constexpr uint32_t kEncodeCapabilities = 0x0C032098; // (capability word) -> capability bits in the pad's layout

constexpr uint32_t kOpQueryLayout = 5;               // the operation asked before reading the capabilities
constexpr int32_t kLayoutEncoded = 1;                // op 5's answer when the word must be re-encoded
constexpr uint32_t kDeviceAttached = 1;              // bit 0 of the device record's first word
constexpr uint32_t kDeviceStatusWords = 20;          // the device record's status words, linked from the pad status

}  // namespace

// Fills the capability words (+0, +4) and the status-words link (+36) of the pad status record `status_address`
// for the device record `device_address`.
//
// An attached device (bit 0 of its first word) is asked for its controller info first; when that fails both
// capability words are cleared and nothing else changes. Then op 5 decides whether the info word is stored as it
// is or re-encoded. For a device that is not attached the info word is never fetched: the original reads its info
// buffer (a stack local) uninitialised, so the word stored is whatever an earlier call left in that stack slot -
// the rewrite reads the same slot at the same depth.
void pad_query_controller(uint32_t status_address, uint32_t device_address) {
    GuestFrame frame(16);  // saved r14, r13, pr and the info word
    const uint32_t infoWord = frame[0];
    const PadStatus status(status_address);

    if (load<uint32_t>(device_address) & kDeviceAttached) {
        if (call_game<int32_t>(kGetControllerInfo, infoWord, device_address) < 0) {
            status.set_word_4(0);
            status.set_word_0(0);
            return;
        }
    }

    uint32_t capabilities;
    if (call_game<int32_t>(kPadOpDispatch, kOpQueryLayout) == kLayoutEncoded) {
        capabilities = call_game<uint32_t>(kEncodeCapabilities, load<uint32_t>(infoWord));
    } else {
        capabilities = load<uint32_t>(infoWord);
    }
    status.set_word_4(capabilities);
    status.set_word_0(load<uint32_t>(status_address + 4));  // the original copies +4 back out of the record
    status.set_tag(device_address + kDeviceStatusWords);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C0320BA, pad_query_controller, game::input::pad_query_controller)
