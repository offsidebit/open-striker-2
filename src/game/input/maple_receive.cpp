// Maple receive path: turning a received status frame into per-port button edges, and clearing a port's
// device information when its device goes away.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {


// Port status record (filled from the received frame).
constexpr uint32_t kStatusCurrent = 0;    // byte: current state
constexpr uint32_t kStatusPrevious = 1;   // byte: state of the previous frame
constexpr uint32_t kStatusPressed = 2;    // byte: bits that went on
constexpr uint32_t kStatusReleased = 3;   // byte: bits that went off
constexpr uint32_t kStatusMode = 4;       // byte: 9 while the current state is non-zero, else 1
constexpr uint32_t kStatusCode = 8;       // byte: response code of the frame
constexpr uint8_t kModeActive = 9, kModeIdle = 1;
constexpr uint8_t kCodeNone = 0xFF;

// Port record.
constexpr uint32_t kPortChanged = 16;     // byte: set to 1 before the block copy
constexpr uint32_t kPortNameOffset = 20;  // 31 characters and a terminating zero
constexpr uint32_t kPortNameLength = 31;
constexpr uint32_t kPortInfoWords = 30;

constexpr uint32_t kReadStatusWord = 0x0C03E450;   // (status, frame)
constexpr uint32_t kDecodeStatus = 0x0C03E40A;     // (status, frame)
constexpr uint32_t kSwapWords = 0x0C05AB68;        // byte-swaps (address, word count) in place
constexpr uint32_t kBlockCopy = 0x0C03E682;        // maple_recv_block_copy(port, status, frame)
constexpr uint32_t kClearPortInfo = 0x0C03E7D8;
constexpr uint32_t kFillWords = 0x0C03ECB0;        // maple_fill_words(address, value, count)

}  // namespace

// Reads the frame's status into `status`, derives the pressed/released bits from the current and previous
// state, byte-swaps the frame in place when the context asks for it (unless the code is 0 or 0xFF), and
// passes changes on: a press marks the port changed and copies the frame's block, a release clears the
// port's device information. The first argument is not used.
int edge_flags(uint32_t /*unused*/, uint32_t port, uint32_t status, uint32_t frame) {
    constexpr uint32_t kSavedBytes = 16;
    GuestFrame stack(kSavedBytes);
    call_game<void>(kReadStatusWord, status, frame);
    call_game<void>(kDecodeStatus, status, frame);

    int8_t current = load<int8_t>(status + kStatusCurrent);
    store<int8_t>(status + kStatusPressed,
                  static_cast<int8_t>((load<int8_t>(status + kStatusPrevious) ^ current) & current));
    current = load<int8_t>(status + kStatusCurrent);
    store<int8_t>(status + kStatusReleased,
                  static_cast<int8_t>((load<int8_t>(status + kStatusPrevious) ^ current) & ~current));

    if (MapleContext::current().byte_order_flag() == 1) {
        const uint8_t code = load<uint8_t>(status + kStatusCode);
        if (code != kCodeNone && code != 0) {
            // The frame's first byte is its length in words, not counting the header word.
            call_game<void>(kSwapWords, frame, static_cast<uint32_t>(load<uint8_t>(frame)) + 1);
        }
    }
    store<uint8_t>(status + kStatusMode, load<int8_t>(status + kStatusCurrent) != 0 ? kModeActive : kModeIdle);
    // The original also loads the released byte here and discards it.
    if (load<int8_t>(status + kStatusPressed) != 0) {
        store<uint8_t>(port + kPortChanged, 1);
        call_game<void>(kBlockCopy, port, status, frame);
    }
    if (load<int8_t>(status + kStatusReleased) != 0) call_game<void>(kClearPortInfo, port);
    return 0;
}

// Clears the port's device information (30 words) and sets its name to "(none)" padded with spaces.
int clear_port_info(uint32_t port) {
    constexpr uint32_t kSavedBytes = 8;
    {
        GuestFrame stack(kSavedBytes);
        call_game<void>(kFillWords, port, 0u, kPortInfoWords);
    }
    constexpr char kNone[] = "(none)";
    for (uint32_t i = 0; i < sizeof kNone - 1; ++i) store<uint8_t>(port + kPortNameOffset + i, kNone[i]);
    for (uint32_t i = sizeof kNone - 1; i < kPortNameLength; ++i) store<uint8_t>(port + kPortNameOffset + i, ' ');
    store<uint8_t>(port + kPortNameOffset + kPortNameLength, 0);
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03E4AE, maple_recv_edge_flags, game::input::edge_flags)
VS2_GAME_FUNCTION(0x0C03E7D8, maple_port_clear_info, game::input::clear_port_info)
