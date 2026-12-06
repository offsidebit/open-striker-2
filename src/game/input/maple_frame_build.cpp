// Appending one command frame to the Maple DMA send list: the transfer descriptor word, the receive buffer address,
// the frame header and the argument words (two blocks), byte-reversed or not depending on the context's
// byte-order mode.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kRingAdvance = 0x0C03DCB4;    // maple_ring_advance(stride)
constexpr uint32_t kMaskAddress = 0x0C03ECC6;    // maple_mask_addr_28(address)
constexpr uint32_t kPortAddressBytes = 0x0C12A870;   // byte per port: Maple address (bits 6-7: the port)

// Context fields.
constexpr uint32_t kWritePointer = 4044;         // word: where the next frame is written
constexpr uint32_t kLastFrameWords = 4056;       // word: words of the frame written last
constexpr uint32_t kWrittenBytes = 4060;         // word: running total of bytes written
constexpr uint32_t kReceiveBuffers = 4072;       // 96-byte banks of a word per port
constexpr uint32_t kReceiveBank = 4276;          // s8: the current bank
constexpr uint32_t kByteOrderMode = 4292;        // word: 1 = big-endian frame layout
constexpr uint32_t kRingStride = 4300;           // word: ring stride, also "ring in use" when positive
constexpr uint32_t kReceiveBankBytes = 96;

constexpr uint32_t kHeaderWords = 3;             // descriptor, receive address and frame header

// The frame: saved r8..r14 and pr (32 bytes) above 24 bytes of locals.
constexpr uint32_t kFrameBytes = 56;
constexpr uint32_t kPortLocal = 0, kDataLocal = 4, kWordsLocal = 8, kAddressLocal = 12, kCodeLocal = 16,
                   kCountLocal = 20;

uint32_t context() { return MapleContext::current().address(); }

uint32_t byte_swapped(uint32_t value) {
    return ((value << 24) & 0xFF000000u) | ((value << 8) & 0x00FF0000u) |
           (static_cast<uint32_t>(static_cast<int32_t>(value) >> 8) & 0x0000FF00u) | ((value >> 24) & 0xFFu);
}

uint32_t big_endian_word(uint32_t bytes) {
    const auto byte = [&](uint32_t i) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(bytes + i))); };
    return ((byte(1) << 16) & 0x00FF0000u) | ((byte(2) << 8) & 0x0000FF00u) | ((byte(0) << 24) & 0xFF000000u) |
           (byte(3) & 0xFFu);
}

}  // namespace

// maple_build_port_frames @0C03DF70: (port, command code, first argument block, its word count; on the stack: the
// second block and its word count). When the ring is in use and the port's bits match the frame written last, the
// ring is advanced first. The frame goes to the context's write pointer (moved past the previous frame): the
// transfer descriptor (port bits << 16 | word count), the receive buffer of the port in the current bank (masked
// to 28 bits), the header (code, Maple address, port bits, word count) and both blocks - in byte-order mode 1 the
// first block is copied as it is and the second assembled big-endian from its bytes, otherwise the header is
// laid out the other way round, the first block byte-swapped and the second copied as it is. Records the frame's
// size (words + 3) and adds its bytes to the running total. Returns 0.
uint32_t maple_build_frame(uint32_t port, uint32_t code, uint32_t data, int32_t count) {
    const uint32_t data2 = stack_argument(0);
    const int32_t count2 = stack_argument<int32_t>(1);
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kPortLocal], port);
    store<uint8_t>(frame[kCodeLocal], static_cast<uint8_t>(code));
    store<uint32_t>(frame[kDataLocal], data);
    const uint32_t words = static_cast<uint32_t>(count + count2);
    store<uint32_t>(frame[kWordsLocal], words + kHeaderWords);
    store<uint8_t>(frame[kAddressLocal], load<uint8_t>(kPortAddressBytes + load<uint32_t>(frame[kPortLocal])));
    const uint32_t portBits = static_cast<uint8_t>(load<int8_t>(frame[kAddressLocal]) & 0xC0);
    const uint32_t portIndex = (portBits >> 6) & 3;

    {
        const uint32_t ctx = context();
        if (load<int32_t>(ctx + kRingStride) > 0 && load<int32_t>(ctx + kLastFrameWords) > 0 &&
            portIndex == ((load<uint32_t>(load<uint32_t>(ctx + kWritePointer)) >> 16) & 3))
            call_game(kRingAdvance, load<uint32_t>(ctx + kRingStride));
    }
    {
        const uint32_t ctx = context();
        const uint32_t previousWords = load<uint32_t>(ctx + kLastFrameWords);
        store<uint32_t>(ctx + kWritePointer, load<uint32_t>(ctx + kWritePointer) + (previousWords << 2));
    }
    const uint32_t countByte = words & 0xFF;
    uint32_t out = load<uint32_t>(context() + kWritePointer);
    store<uint32_t>(frame[kCountLocal], countByte);
    store<uint32_t>(out, (portIndex << 16) | countByte);
    {
        const PushedWords receiveSlot{out + 4};
        const uint32_t ctx = context();
        const uint32_t bank = static_cast<uint8_t>(static_cast<uint32_t>(load<int8_t>(ctx + kReceiveBank)) * kReceiveBankBytes);
        const uint32_t buffer = load<uint32_t>(ctx + kReceiveBuffers + bank + (load<uint32_t>(frame[kPortLocal]) << 2));
        store<uint32_t>(out + 4, call_game<uint32_t>(kMaskAddress, buffer));
    }
    out += 8;

    const uint32_t codeByte = static_cast<uint8_t>(load<int8_t>(frame[kCodeLocal]));
    uint32_t source = load<uint32_t>(frame[kDataLocal]);
    store<uint32_t>(frame[kDataLocal], codeByte);
    store<uint32_t>(frame[kPortLocal], static_cast<uint8_t>(load<int8_t>(frame[kAddressLocal])));
    if (load<uint32_t>(context() + kByteOrderMode) == 1) {
        store<uint32_t>(out, ((load<uint32_t>(frame[kDataLocal]) << 24) & 0xFF000000u) |
                                 ((load<uint32_t>(frame[kPortLocal]) << 16) & 0x00FF0000u) |
                                 ((portBits << 8) & 0x0000FF00u) | load<uint32_t>(frame[kCountLocal]));
        out += 4;
        for (int32_t i = 0; i < count; ++i, source += 4, out += 4) store<uint32_t>(out, load<uint32_t>(source));
    } else {
        store<uint32_t>(out, ((portBits << 16) & 0x00FF0000u) | ((load<uint32_t>(frame[kPortLocal]) << 8) & 0x0000FF00u) |
                                 ((words << 24) & 0xFF000000u) | load<uint32_t>(frame[kDataLocal]));
        out += 4;
        for (int32_t i = 0; i < count; ++i, source += 4, out += 4) store<uint32_t>(out, byte_swapped(load<uint32_t>(source)));
    }

    if (load<uint32_t>(context() + kByteOrderMode) == 1) {
        for (int32_t i = 0; i < count2; ++i, out += 4) store<uint32_t>(out, big_endian_word(data2 + 4 * static_cast<uint32_t>(i)));
    } else {
        for (int32_t i = 0; i < count2; ++i, out += 4) store<uint32_t>(out, load<uint32_t>(data2 + 4 * static_cast<uint32_t>(i)));
    }

    store<uint32_t>(context() + kLastFrameWords, load<uint32_t>(frame[kWordsLocal]));
    const uint32_t ctx = context();
    store<uint32_t>(ctx + kWrittenBytes, load<uint32_t>(ctx + kWrittenBytes) + (load<uint32_t>(frame[kWordsLocal]) << 2));
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03DF70, maple_build_port_frames, game::input::maple_build_frame)
