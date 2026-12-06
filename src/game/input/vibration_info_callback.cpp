// The vibration unit's information reply: the parser of a maple reply (0C03712C) and the callback that sends it
// (0C037238, passed to maple_cmd_send_cmd10_checked as its completion routine).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kUnitRecords = 0x0C1BAC78;     // 28-byte records per port
constexpr uint32_t kRecordBytes = 28;
constexpr uint32_t kParseReply = 0x0C03712C;      // engine_scale_clamp_byte
constexpr uint32_t kSendCommand10 = 0x0C031A30;   // maple_cmd_send_cmd10_checked(port, 256, count, callback)
constexpr uint32_t kCallback = 0x0C037238;
constexpr uint32_t kVibrationFunction = 0x100;
constexpr uint32_t kReplyLengthWords = 8;

// engine_scale_clamp_byte(_, _, reply, status; stack: out, nibble): decodes a vibration reply. `status` points at the
// reply's function word (bit 0x100 must be set) and byte +4 of `reply` holds the length (8); the payload is the
// block at reply+8 (+8 bytes). Writes the payload's high nibble through the sixth argument when it is not 0 and 8
// bytes to the fifth: two 2-bit fields, four flag bytes and the two final bytes by the mode in the low nibble.
// Returns 0, or -2 when the reply is not a vibration reply.
int32_t parse_vibration_reply(uint32_t, uint32_t, uint32_t reply, uint32_t status) {
    const uint32_t out = stack_argument(0), nibble = stack_argument(1);
    if ((load<uint32_t>(status) & kVibrationFunction) == 0 || load<uint8_t>(reply + 4) != kReplyLengthWords) return -2;
    const uint32_t data = load<uint32_t>(reply + 8) + 8;
    if (nibble != 0) store<uint32_t>(nibble, (load<uint8_t>(data) >> 4) & 15);
    const uint32_t flags = load<uint8_t>(data + 1);
    store<uint8_t>(out, static_cast<uint8_t>((load<uint8_t>(data) >> 2) & 3));
    store<uint8_t>(out + 1, static_cast<uint8_t>(load<uint8_t>(data) & 3));
    store<uint8_t>(out + 2, (flags & 128) ? 1 : 0);
    store<uint8_t>(out + 3, (flags & 64) ? 1 : 0);
    store<uint8_t>(out + 4, (flags & 32) ? 1 : 0);
    store<uint8_t>(out + 5, (flags & 16) ? 1 : 0);
    uint8_t first, second;
    switch (flags & 15) {
        case 0: first = load<uint8_t>(data + 2); second = load<uint8_t>(data + 3); break;
        case 1: first = second = load<uint8_t>(data + 2); break;
        case 15: first = second = 0; break;
        default: first = second = 255; break;
    }
    store<uint8_t>(out + 6, first);
    store<uint8_t>(out + 7, second);
    return 0;
}

// engine_vibration_set_levels_full(port, r5, reply, status): the maple completion for a vibration information
// request. Clears the port record's word 0, parses the reply into a 12-byte frame, hands the result to the record's
// callback (word 16) as (nibble, result, bytes, record word 8). Then, when the result is 0 - or, without a callback,
// whatever the caller's r12 held - and the retry byte (record +24) is above the retry count (+20), it counts the
// retry and sends the request again with this routine as the completion.
void vibration_reply_complete(uint32_t port, uint32_t, uint32_t reply, uint32_t status) {
    const uint32_t callerR12 = g_cpu.r[12];
    GuestFrame frame(28);   // r14, r13, r12, pr, then 12 bytes: the nibble word and the 8 decoded bytes
    multiply_s16(port, kRecordBytes);
    const uint32_t record = kUnitRecords + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(g_cpu.macl)));
    store<uint32_t>(record, 0);
    uint32_t parsed = callerR12;   // without a callback the test below sees the caller's r12
    const uint32_t callback = load<uint32_t>(record + 16);
    if (callback != 0) {
        {
            PushedWords pushed{frame[0], frame[4]};
            parsed = call_game<uint32_t>(kParseReply, port, 0u, reply, status);
        }
        call_game<uint32_t>(callback, load<uint32_t>(frame[0]), parsed, frame[4], load<uint32_t>(record + 8));
    }
    if (parsed != 0) return;
    const uint32_t retries = load<uint32_t>(record + 20);
    if (load<uint8_t>(record + 24) > retries) {
        store<uint32_t>(record + 20, retries + 1);
        call_game<void>(kSendCommand10, port, 256u, retries + 1, kCallback);
    }
}

}  // namespace
}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03712C, vibration_parse_reply, game::input::parse_vibration_reply)
VS2_GAME_FUNCTION(0x0C037238, vibration_reply_complete, game::input::vibration_reply_complete)
