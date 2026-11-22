// Resetting the Maple driver's context block: the DMA ring pointers into the send and receive buffers, the port
// records, the per-unit status bytes, the driver's tunables and the four-letter section tags that mark the
// block's parts in memory.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/records.h"
#include "libc/runtime.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kFillWords = 0x0C03ECB0;       // maple_fill_words(address, value, count)
constexpr uint32_t kClearPortInfo = 0x0C03E7D8;   // maple_port_clear_info(record)
constexpr uint32_t kSetFlag10C4 = 0x0C03D930;     // maple_set_flag_10c4(value)
constexpr uint32_t kSetDmaBase = 0x0C03ECD0;      // maple_set_dma_base()

// Context fields (bytes from the start of the block).
constexpr uint32_t kSendBuffer = 4036, kReceiveBuffer = 4040, kSendCursor = 4044;
constexpr uint32_t kReceiveSlots = 4072;          // 24 words, then 24 more at +96
constexpr uint32_t kSecondSlots = 96;
constexpr uint32_t kSlotStride = 1024, kSecondHalf = 24576;
constexpr uint32_t kSendStart = 4264, kSendLimit = 4268, kSendBytes = 12288;
constexpr uint32_t kRequestWords = 4, kRequestWordCount = 8;
constexpr uint32_t kPortWords = 40, kPortWordCount = 264;
constexpr uint32_t kPortInfo = 1100, kPortInfoStride = 120;
constexpr uint32_t kUnitStatus = 3984;            // one byte per unit, six units per port
constexpr uint32_t kUnits = 24, kPorts = 4, kUnitsPerPort = 6;
constexpr uint8_t kMainUnitPresent = 82, kSubUnitPresent = 69;   // 'R', 'E'

constexpr uint32_t kSystemBusRevision = 0xA05F689C;   // SB_SBREV
constexpr uint32_t kPortBits = 0x0C12A840;            // u8 per port: 1, 2, 4, 8
constexpr uint8_t kAllPorts = 15, kFirstThreePorts = 7;

// Tunables and words set to fixed values, in the original's order.
struct ContextWord {
    uint32_t offset, value;
};
constexpr ContextWord kSettings[] = {
    {4288, 0xC3500000}, {4060, 0},  {4056, 0}, {4064, 1}, {4296, 0}, {4332, 0}, {4328, 0}, {4300, 5},
    {4304, 0},          {4312, 10}, {4316, 5}, {4320, 0}, {4324, 0}, {4012, 0}, {4016, 0}, {4028, 0},
};
// Section tags, four ASCII letters each in memory order.
constexpr ContextWord kTags[] = {
    {0, 0x54524F50},    {36, 0x20564544},   {1096, 0x4F464E49}, {3980, 0x4C424E45}, {4008, 0x54415453},
    {4068, 0x52444152}, {4284, 0x54554F54}, {4308, 0x43515244}, {4336, 0x434E5546}, {4344, 0x20444E45},
};   // "PORT", "DEV ", "INFO", "ENBL", "STAT", "RADR", "TOUT", "DRQC", "FUNC", "END "

// The context is found through the global pointer at every access, as in the original.
uint32_t context() { return MapleContext::current().address(); }
uint32_t field(uint32_t offset) { return context() + offset; }

}  // namespace

// maple_reset_ports_and_rings: clears and lays out the context block (see the top of the file). The status bytes of
// the ports present on this system bus revision (port D only after revision 1) are marked: 82 for the port's main
// unit, 69 for its five sub-units.
void reset_ports_and_rings() {
    GuestFrame frame(36);   // r8, r9, r11..r14, pr and two locals
    store<uint32_t>(field(4276), 0);
    store<uint32_t>(field(4280), 0);
    for (uint32_t slot = 0; slot < kUnits; ++slot) {
        store<uint32_t>(field(kReceiveSlots + 4 * slot), load<uint32_t>(field(kReceiveBuffer)) + kSlotStride * slot);
        store<uint32_t>(field(kReceiveSlots + kSecondSlots + 4 * slot),
                        load<uint32_t>(field(kReceiveBuffer)) + kSecondHalf + kSlotStride * slot);
    }
    store<uint32_t>(field(kSendStart), load<uint32_t>(field(kSendBuffer)));
    store<uint32_t>(field(kSendLimit), load<uint32_t>(field(kSendBuffer)) + kSendBytes);
    store<uint32_t>(field(kSendCursor), load<uint32_t>(field(kSendStart)));
    call_game(kFillWords, field(kRequestWords), 0, kRequestWordCount);
    call_game(kFillWords, field(kPortWords), 0, kPortWordCount);
    for (uint32_t port = 0; port < kUnits; ++port) {
        const int16_t offset = static_cast<int16_t>(multiply_s16(kPortInfoStride, port));
        call_game(kClearPortInfo, field(kPortInfo) + static_cast<uint32_t>(static_cast<int32_t>(offset)));
    }
    for (uint32_t unit = 0; unit < kUnits; ++unit) store<uint8_t>(field(kUnitStatus + unit), 0);

    const uint32_t portBits = frame[4];
    copy_bytes(portBits, kPortBits, kPorts);
    // The revision register is read as a word, as in the original; its low byte is the revision.
    const uint8_t present = (load<uint32_t>(kSystemBusRevision) & 0xFF) > 1 ? kAllPorts : kFirstThreePorts;
    store<uint8_t>(frame[0], present);
    for (uint32_t port = 0; port < kPorts; ++port) {
        if ((load<int8_t>(frame[0]) & load<int8_t>(portBits + port)) == 0) continue;
        const uint32_t first = kUnitStatus + kUnitsPerPort * port;
        store<uint8_t>(field(first), kMainUnitPresent);
        for (uint32_t sub = 1; sub < kUnitsPerPort; ++sub) store<uint8_t>(field(first + sub), kSubUnitPresent);
    }

    for (const ContextWord& setting : kSettings) store<uint32_t>(field(setting.offset), setting.value);
    for (const ContextWord& tag : kTags) store<uint32_t>(field(tag.offset), tag.value);
    call_game(kSetFlag10C4, 0);
    call_game(kSetDmaBase);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03DA3C, maple_reset_ports_and_rings, game::input::reset_ports_and_rings)
