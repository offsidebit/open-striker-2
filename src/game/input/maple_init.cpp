// Initialisation of the Maple driver context: the DMA buffers, the bus setup and the first commands.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kContext = 0x0C1BF0C8;
constexpr uint32_t kPortTable = 0x0C12A888;        // four words: the ports to probe


constexpr uint32_t kBufferAlignment = 32;
constexpr uint32_t kUncachedBase = 0xA0000000;
constexpr uint32_t kConfigSignature = 0x6155404F;
constexpr uint32_t kPortCount = 4;

constexpr uint32_t kSetupBus = 0x0C03DA3C;
constexpr uint32_t kSendCommand1 = 0x0C03E8B8;     // (port)
constexpr uint32_t kSetDoneFlag = 0x0C03EC9C;

// Rounds a context word up to the next multiple of 32 (a no-op when aligned).
void align_word(uint32_t address) {
    if (load<uint32_t>(address) & (kBufferAlignment - 1)) {
        store<uint32_t>(address, load<uint32_t>(address) + kBufferAlignment);
        store<uint32_t>(address, load<uint32_t>(address) & ~(kBufferAlignment - 1));
    }
}

}  // namespace

// Points the driver at its context, installs the two DMA buffers (aligned and made uncached), sets up the bus,
// sends the first command to each port that is marked active, and fills the configuration block. Returns 0.
uint32_t maple_init_context(uint32_t send_buffer, uint32_t /*unused*/, uint32_t receive_buffer) {
    GuestFrame frame(32);  // seven saved registers and the return address
    store<uint32_t>(kMapleContextPointer, kContext);
    store<uint32_t>(MapleContext(kContext).send_buffer_address(), send_buffer);
    store<uint32_t>(MapleContext::current().receive_buffer_address(), receive_buffer);
    align_word(MapleContext::current().send_buffer_address());
    align_word(MapleContext::current().receive_buffer_address());
    for (const bool receive : {false, true}) {
        const MapleContext context = MapleContext::current();
        const uint32_t word = receive ? context.receive_buffer_address() : context.send_buffer_address();
        store<uint32_t>(word, load<uint32_t>(word) | kUncachedBase);
    }

    call_game<void>(kSetupBus);
    for (uint32_t i = 0; i < kPortCount; ++i) {
        const uint32_t port = load<uint32_t>(kPortTable + 4 * i);
        if (MapleContext::current().port_active(port) != 0) {
            call_game<uint32_t>(kSendCommand1, load<uint32_t>(kPortTable + 4 * i));
        }
    }
    call_game<void>(kSetDoneFlag);
    MapleContext::current().set_stop_flag(1);

    MapleConfig(MapleContext::current().dma_state()).set_signature(kConfigSignature);
    MapleConfig(MapleContext::current().dma_state()).set_zero(0);
    const MapleContext context = MapleContext::current();
    const MapleConfig config(context.dma_state());
    const uint32_t flags = context.config_source_b() | context.config_source_a();
    config.set_flags(flags);
    MapleConfig(MapleContext::current().dma_state()).set_enabled(1);
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D070, maple_init_context, game::input::maple_init_context)
