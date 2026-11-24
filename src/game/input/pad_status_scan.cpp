// The full scan of the Maple ports for the pad records: for every port it maps the reply status to a result code and,
// on every sixth port, refreshes the pad record from the controller's status block.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kEnableFlag = 0x0C12A610;          // word: the scan does nothing while it is zero
constexpr uint32_t kPadRecords = 0x0C1B1FAC;          // 52-byte pad records, indexed by port
constexpr uint32_t kPadRecordBytes = 52;
constexpr uint32_t kResultCodes = 0x0C1B248C;         // a word per port: the mapped status code
constexpr uint32_t kInvertedModeFlag = 0x0C1B24EC;    // word: selects the polarity of the edge words (pad.cpp)
constexpr uint32_t kPortCount = 24, kScanStep = 6;

constexpr uint32_t kGetPortEntry = 0x0C0310EE;        // maple_get_port_entry(port)
constexpr uint32_t kTouchRequestEntry = 0x0C031102;   // maple_touch_request_entry(port) -> the request entry
constexpr uint32_t kMapStatusCode = 0x0C03210A;       // maple_map_status_code(pad, request, port entry)
constexpr uint32_t kQueryController = 0x0C0320BA;     // pad_query_controller(pad, request)
constexpr uint32_t kParseStatusBlock = 0x0C031F02;    // pad_parse_status_block(pad, port entry, port)
constexpr uint32_t kStateStep28 = 0x0C03F3A0;         // engine_state_step_28(count, pad, port entry, request)
constexpr uint32_t kFillPadStatus = 0x0C031EC4;       // maple_fill_pad_status(pad)

constexpr uint32_t kPadButtons = 8, kPadButtonsInverted = 12, kPadPressed = 16, kPadChanged = 20;
constexpr uint32_t kPadRequestStatus = 36, kPadPreviousButtons = 44, kPadRequest = 48;
constexpr uint32_t kRequestStatusOffset = 20;         // the request entry's word kept in the pad record
constexpr uint32_t kRequestFlagsGetStatus = 0x21, kRequestFlagsRead = 0x40;
constexpr uint32_t kEntryStatusByte = 2, kEntryCommandByte = 4, kEntryCommandStatus = 8;

}  // namespace

// maple_map_status_code_full @0C03213E: for every port (while the enable word is non-zero) looks up its port entry
// and request entry, remembers the request and the previous buttons in the pad record, maps the status code into the
// code table (the shadow's address is also pushed as an extra word for the call). Every sixth port is then scanned:
// by the request's flags the controller is queried and its status block parsed (flag 0x21), or the state step is run
// (flag 0x40), or the pad status is reset to its defaults, when the entry's byte +2 is zero and its byte +4 is 8;
// the pad's inverted buttons and the pressed / changed edge words follow. The other ports only record the request's
// status word in the pad.
void map_status_codes_full() {
    if (load<uint32_t>(kEnableFlag) == 0) return;
    GuestFrame frame(32);   // r8..r14 and pr
    uint32_t counted = 0;
    for (uint32_t port = 0;;) {
        const uint32_t entry = call_game<uint32_t>(kGetPortEntry, port);
        const uint32_t request = call_game<uint32_t>(kTouchRequestEntry, port);
        const uint32_t pad = kPadRecords +
                             static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(multiply_s16(port, kPadRecordBytes))));
        store<uint32_t>(pad + kPadRequest, request);
        store<uint32_t>(pad + kPadPreviousButtons, load<uint32_t>(pad + kPadButtons));
        const uint32_t resultSlot = kResultCodes + (port << 2);
        uint32_t code;
        {
            PushedWords pushed{resultSlot};
            code = call_game<uint32_t>(kMapStatusCode, pad, request, entry);
        }
        store<uint32_t>(resultSlot, code);
        if (game_mod(static_cast<int32_t>(port), static_cast<int32_t>(kScanStep)) != 0) {
            store<uint32_t>(pad + kPadRequestStatus, request + kRequestStatusOffset);
        } else {
            const uint32_t flags = load<uint32_t>(request);
            const bool ready = load<int8_t>(entry + kEntryStatusByte) == 0 &&
                               load<uint8_t>(entry + kEntryCommandByte) == kEntryCommandStatus;
            if ((flags & kRequestFlagsGetStatus) != 0 && ready) {
                call_game(kQueryController, pad, request);
                call_game(kParseStatusBlock, pad, entry, port);
            } else if ((load<uint32_t>(request) & kRequestFlagsRead) != 0 && ready) {
                call_game(kStateStep28, counted, pad, entry, request);
            } else {
                call_game(kFillPadStatus, pad);
            }
            store<uint32_t>(pad + kPadButtonsInverted, ~load<uint32_t>(pad + kPadButtons));
            uint32_t changed;
            if (load<uint32_t>(kInvertedModeFlag) == 0) {
                changed = load<uint32_t>(pad + kPadPreviousButtons) ^ load<uint32_t>(pad + kPadButtons);
                store<uint32_t>(pad + kPadPressed, load<uint32_t>(pad + kPadButtons) & changed);
                changed &= load<uint32_t>(pad + kPadButtonsInverted);
            } else {
                changed = load<uint32_t>(pad + kPadPreviousButtons) ^ load<uint32_t>(pad + kPadButtons) ^ 0xFFFFFFFFu;
                store<uint32_t>(pad + kPadPressed, load<uint32_t>(pad + kPadButtons) | changed);
                changed |= load<uint32_t>(pad + kPadButtonsInverted);
            }
            store<uint32_t>(pad + kPadChanged, changed);
            ++counted;
        }
        ++port;
        if (port >= kPortCount) break;
        loop_back_edge(0x0C03218A);
    }
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03213E, maple_map_status_code_full, game::input::map_status_codes_full)
