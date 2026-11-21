// Katana Maple driver: queueing one command frame for a port in the DMA command buffer.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kRingAdvance = 0x0C03DCB4;      // maple_ring_advance(filler words)
constexpr uint32_t kPhysicalAddress = 0x0C03ECC6;  // maple_mask_addr_28(address)
constexpr uint32_t kUnitAddresses = 0x0C12A870;    // byte per port: the Maple address of its unit

// Driver context words.
constexpr uint32_t kPortRecordBytes = 44;
constexpr uint32_t kWritePosition = 4044;          // word: start of the last command (the next write position while 4056 is 0)
constexpr uint32_t kLastCommandWords = 4056;       // words of the last command, descriptor included
constexpr uint32_t kQueuedBytes = 4060;
constexpr uint32_t kNextTag = 4064;                // word: tag of the next command, 1..0x7FFFFFFF
constexpr uint32_t kReplyBuffers = 4072;           // two banks of one word per port, 96 bytes apart
constexpr uint32_t kReplyBankBytes = 96;
constexpr uint32_t kReplyBank = 4276;              // byte: 0 or 1, the bank being filled
constexpr uint32_t kFillerWords = 4300;            // filler between two commands to the same port (0: none)

constexpr uint32_t kTagMask = 0x7FFFFFFF;
constexpr uint32_t kDescriptorWords = 3;           // DMA descriptor (2 words) and frame header

// Port record of the context.
class PortRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int8_t command() const { return load<int8_t>(at(6)); }   // the command in flight, 0 when idle
    void set_command(int8_t v) const { store<int8_t>(at(6), v); }
    uint32_t tag() const { return load<uint32_t>(at(24)); }
    void set_tag(uint32_t v) const { store<uint32_t>(at(24), v); }
};

constexpr int32_t kErrorBusy = -1;

uint32_t context() { return load<uint32_t>(kMapleContextPointer); }

uint32_t byte_swapped(uint32_t word) {
    return ((word << 24) & 0xFF000000) | ((word << 8) & 0x00FF0000) |
           (static_cast<uint32_t>(static_cast<int32_t>(word) >> 8) & 0x0000FF00) | ((word >> 24) & 0xFF);
}

// A word assembled from four bytes, the first one highest.
uint32_t big_endian_word(uint32_t address) {
    const auto byte = [address](uint32_t i) { return static_cast<uint32_t>(load<int8_t>(address + i)); };
    return ((byte(1) << 16) & 0x00FF0000) | ((byte(2) << 8) & 0x0000FF00) | ((byte(0) << 24) & 0xFF000000) |
           (byte(3) & 0xFF);
}

}  // namespace

// maple_send_command: queues command `code` for `port` with `count` argument words from `arguments` and, from the
// stack, `extra_count` more words from `extra`. Fails with -1 while the port has a command in flight. Otherwise
// the port's command is recorded, filler words separate it from a preceding command to the same port, and after
// the previous command it writes the DMA descriptor (port, length, physical address of the port's reply buffer in
// the bank being filled), the frame header (code, unit address, port address, length) and the data - the argument
// words byte-swapped unless the context says frames are byte-reversed, the extra words byte-swapped only then.
// Returns the tag given to the command.
uint32_t maple_send_command(uint32_t port, uint32_t code, uint32_t arguments, int32_t count) {
    const uint32_t extra = stack_argument(0);
    const int32_t extraCount = stack_argument<int32_t>(1);
    GuestFrame frame(60);  // seven saved registers, the return address and seven locals

    const int32_t recordOffset = static_cast<int16_t>(multiply_s16(kPortRecordBytes, port));
    const auto record = [recordOffset] {
        return PortRecord(MapleContext::current().port_table() + static_cast<uint32_t>(recordOffset));
    };
    if (record().command() != 0) return static_cast<uint32_t>(kErrorBusy);
    record().set_command(static_cast<int8_t>(code));

    const uint32_t words = static_cast<uint32_t>(count + extraCount);
    const uint32_t unitAddress = static_cast<uint8_t>(load<int8_t>(kUnitAddresses + port));
    const uint32_t portAddress = unitAddress & 0xC0;
    const uint32_t portBits = (portAddress >> 6) & 3;

    const uint32_t ctx = context();
    if (load<int32_t>(ctx + kFillerWords) > 0 && load<int32_t>(ctx + kLastCommandWords) > 0) {
        const uint32_t previousDescriptor = load<uint32_t>(load<uint32_t>(ctx + kWritePosition));
        if (((previousDescriptor >> 16) & 3) == portBits) {
            call_game<uint32_t>(kRingAdvance, load<uint32_t>(ctx + kFillerWords));
        }
    }

    // Step past the previous command.
    store<uint32_t>(context() + kWritePosition, load<uint32_t>(context() + kWritePosition) +
                                                    (load<uint32_t>(context() + kLastCommandWords) << 2));
    const uint32_t lengthByte = words & 0xFF;
    uint32_t out = load<uint32_t>(context() + kWritePosition);
    store<uint32_t>(out, (portBits << 16) | lengthByte);
    const uint32_t replyAddressWord = out + 4;
    out += 8;
    {
        const PushedWords saved{replyAddressWord};
        const uint32_t bank = static_cast<uint32_t>(load<int8_t>(context() + kReplyBank) * kReplyBankBytes) & 0xFF;
        const uint32_t reply = load<uint32_t>(context() + kReplyBuffers + bank + 4 * port);
        const uint32_t physical = call_game<uint32_t>(kPhysicalAddress, reply);
        store<uint32_t>(replyAddressWord, physical);
    }

    const uint32_t codeByte = code & 0xFF;
    if (MapleContext::current().byte_order_flag() == 1) {
        store<uint32_t>(out, ((codeByte << 24) & 0xFF000000) | ((unitAddress << 16) & 0x00FF0000) |
                                 ((portAddress << 8) & 0x0000FF00) | lengthByte);
        out += 4;
        for (int32_t i = 0; i < count; ++i, out += 4) store<uint32_t>(out, load<uint32_t>(arguments + 4 * i));
    } else {
        store<uint32_t>(out, ((portAddress << 16) & 0x00FF0000) | ((unitAddress << 8) & 0x0000FF00) |
                                 ((words << 24) & 0xFF000000) | codeByte);
        out += 4;
        for (int32_t i = 0; i < count; ++i, out += 4) {
            store<uint32_t>(out, byte_swapped(load<uint32_t>(arguments + 4 * i)));
        }
    }

    if (MapleContext::current().byte_order_flag() == 1) {
        for (int32_t i = 0; i < extraCount; ++i, out += 4) store<uint32_t>(out, big_endian_word(extra + 4 * i));
    } else {
        for (int32_t i = 0; i < extraCount; ++i, out += 4) store<uint32_t>(out, load<uint32_t>(extra + 4 * i));
    }

    const uint32_t commandWords = words + kDescriptorWords;
    store<uint32_t>(context() + kLastCommandWords, commandWords);
    store<uint32_t>(context() + kQueuedBytes, load<uint32_t>(context() + kQueuedBytes) + (commandWords << 2));
    const uint32_t tag = load<uint32_t>(context() + kNextTag);
    store<uint32_t>(context() + kNextTag, tag + 1);
    record().set_tag(tag);
    store<uint32_t>(context() + kNextTag, load<uint32_t>(context() + kNextTag) & kTagMask);
    if (load<uint32_t>(context() + kNextTag) == 0) store<uint32_t>(context() + kNextTag, 1);
    return record().tag();
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03DCF8, maple_send_command, game::input::maple_send_command)
