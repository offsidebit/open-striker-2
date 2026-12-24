// Maple driver start-up and its small helpers: the context word stores (the counterparts of maple_context_words.cpp's
// loads), the start-up routine that lays out the DMA buffers and the per-port tables (maple_scan_all_ports, which
// the original names after its last step but which is the driver's set-up), its caller with the interrupt mask
// raised, the shutdown that waits for the hardware to go idle, the command-table entry preparation and the
// command-10 sender with a completion routine.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "libc/functions.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kContextBase = 0x0C1BF0C8;        // the Maple context block the global pointer is set to
constexpr uint32_t kMaplePort = 0xA0000000;          // uncached-mirror bits ORed into the DMA buffer addresses

// Context offsets the set-up touches.
constexpr uint32_t kOffsetFlag = 4032;               // "ready" flag (MapleContext::set_stop_flag)
constexpr uint32_t kOffsetSendBuffer = 4036, kOffsetReceiveBuffer = 4040, kOffsetReceiveStart = 4044;
constexpr uint32_t kOffsetPortActive = 3984;         // 24 bytes: 'r' (114) or 'e' (101) per attached port, else 0
constexpr uint32_t kOffsetBufferTable = 4072;        // 24 words, then the same table +96 (buffer + 1024)
constexpr uint32_t kOffsetReceiveCopy = 4264, kOffsetReceiveEnd = 4268;
constexpr uint32_t kOffsetHardware = 4340;           // pointer to the register block the shutdown/start-up write
constexpr uint32_t kOffsetConfigA = 4288, kOffsetConfigB = 4304;
constexpr uint32_t kPortCount = 24;
constexpr uint32_t kBufferStride = 1024;
constexpr uint32_t kAlign = 32;
constexpr uint32_t kActiveByte = 114, kPresentByte = 101;
constexpr uint32_t kHardwareKey = 0x6155404F;

constexpr uint32_t kCmd1PortTable = 0x0C12A888;      // four words: the ports 0, 6, 12, 18 asked for device info
constexpr uint32_t kCmd1PortCount = 4;

constexpr uint32_t kBusyByteHolder = 0x0C052610;     // word: address of the byte used as a busy lock
constexpr uint32_t kBusyMessage = 0x0C12A588;        // message handed to the fatal-error reporter
constexpr uint32_t kGlobalA = 0x0C12A898, kGlobalB = 0x0C12A89C;
constexpr uint32_t kHandleTable = 0x0C1B19C8;        // interrupt handles returned by the enable calls
constexpr uint32_t kDmaRegion = 0x0C1B1A58;          // 576 bytes cleared by the shutdown
constexpr uint32_t kDmaRegionBytes = 576;
constexpr uint32_t kDmaControl = 0xA05F6920;
constexpr uint32_t kDmaControlMask = 0xFFFFCFFF;
constexpr uint32_t kPrepareTable = 0x0C1B1CD8;       // 12-byte command records
constexpr uint32_t kReadyFlagWord = 0x0C1B1F18;      // set to 1 once the driver has started
constexpr uint32_t kTimeoutLong = 100000, kTimeoutShort = 17000;
constexpr uint32_t kHardwareBusyBit = 1;
constexpr int32_t kErrorBusy = -2;
constexpr uint32_t kLockedBit = 0x80;

uint32_t context_address() { return MapleContext::current().address(); }

void store_context_word(uint32_t offset, uint32_t value) { bus::store<uint32_t>(context_address() + offset, value); }

// Rounds a buffer address up to the 32-byte DMA alignment: `if (a & 31) a = (a + 32) & -32`.
uint32_t align_buffer(uint32_t address) {
    if ((address & (kAlign - 1)) != 0) address = (address + kAlign) & ~(kAlign - 1);
    return address;
}

// test-and-set on the lock byte: sets bit 7 and reports whether it was clear.
bool take_busy_lock() {
    const uint32_t address = bus::load<uint32_t>(kBusyByteHolder);
    const uint8_t previous = bus::load<uint8_t>(address);
    bus::store<uint8_t>(address, static_cast<uint8_t>(previous | kLockedBit));
    return previous == 0;
}

}  // namespace

// maple_ctx_store_10c0 @0C03D914: the value goes into the high halfword of the word at 0x10C0.
void store_context_10c0(uint32_t value) { store_context_word(0x10C0, value << 16); }

// maple_ctx_store_10c8 @0C03D988.
void store_context_10c8(uint32_t value) { store_context_word(0x10C8, value); }

// maple_ctx_store_10cc @0C03D948.
void store_context_10cc(uint32_t value) { store_context_word(0x10CC, value); }

// maple_ctx_store_10d0 @0C03D95C.
void store_context_10d0(uint32_t value) { store_context_word(0x10D0, value); }

// maple_ctx_store_10d8 @0C03D99C (device-information retry counter).
void store_context_10d8(uint32_t value) { store_context_word(0x10D8, value); }

// maple_ctx_store_10dc @0C03D9D4.
void store_context_10dc(uint32_t value) { store_context_word(0x10DC, value); }

// maple_ctx_store_0fac @0C03D9E8.
void store_context_0fac(uint32_t value) { store_context_word(0x0FAC, value); }

// maple_ctx_store_0fbc @0C03DA1E.
void store_context_0fbc(uint32_t value) { store_context_word(0x0FBC, value); }

// maple_ctx_store_10e0 @0C03D9B0: the value goes into both words 0x10E0 and 0x10E4.
void store_context_10e0_pair(uint32_t value) {
    const uint32_t context = context_address();
    bus::store<uint32_t>(context + 0x10E0, value);
    bus::store<uint32_t>(context + 0x10E4, value);
}

// maple_ctx_at_offset @0C03D88E: the address of entry `index` of the 8-byte records that start at +4.
uint32_t context_entry_address(uint32_t index) { return context_address() + 4 + (index << 3); }

// maple_read_two_globals @0C03D970: copies the two globals to the destinations that are not null.
void read_two_globals(uint32_t first, uint32_t second) {
    if (first != 0) bus::store<uint32_t>(first, bus::load<uint32_t>(kGlobalA));
    if (second != 0) bus::store<uint32_t>(second, bus::load<uint32_t>(kGlobalB));
}

// maple_cmd_common_prepare @0C031800: records (port, callback, count) in the 12-byte command record the port's
// slot designates; returns 0. The slot is 2 * port plus the signed halfword at context +4032.
uint32_t prepare_command_record(uint32_t port, uint32_t callback, uint32_t count) {
    const uint32_t context = context_address();
    uint32_t slot = port << 1;
    slot += static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(context + kOffsetFlag)));
    uint32_t record = slot + (slot << 1);
    record <<= 2;
    record = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(record)));
    record += kPrepareTable;
    bus::store<uint32_t>(record + 8, callback);
    bus::store<uint32_t>(record + 4, count);
    bus::store<uint32_t>(record, port);
    return 0;
}

// maple_send_command_0xfc @0C03EB50: command 0xFC with no argument blocks.
uint32_t send_command_0xfc(uint32_t port) {
    return call::maple_send_command(port, 0xFCu, 0u, 0u, 0, 0);
}

// maple_cmd_send_cmd10_checked @0C031A30(port, function, count, callback): the GET_MEDIA_INFO sender under the busy
// lock. -2 (after reporting) when the lock was taken; otherwise the sender's result, with the command record
// prepared (port, callback, result) when the result is positive, the lock released and the service poll run when one is
// pending.
int32_t send_cmd10_checked(uint32_t port, uint32_t function, uint32_t count, uint32_t callback) {
    if (!take_busy_lock()) {
        call::maple_device_entry_or_null(PrintfWords{kBusyMessage});
        return kErrorBusy;
    }
    const int32_t result = call::maple_cmd_send_cmd10(port, function, count);
    if (result > 0) call::maple_cmd_common_prepare(port, callback,
                                                   static_cast<uint32_t>(result));
    bus::store<uint8_t>(bus::load<uint32_t>(kBusyByteHolder), 0);
    if (MapleContext::current().poll_pending() != 0) static_cast<uint32_t>(call::maple_service_poll());
    return result;
}

// maple_timer_wait_counter @0C03D77C: waits (by the timer counter) until the hardware block drops its busy bit,
// first up to 100000 counts, then, after writing the block's three clear words, the key, the 0xC3500000 control word
// and the 0x0CFF0000 buffer word, up to 17000 counts. Returns 0.
uint32_t wait_for_hardware_idle() {
    const auto hardware = [] { return bus::load<uint32_t>(context_address() + kOffsetHardware); };
    uint32_t start = call::tmr_read_counter0();
    while ((bus::load<uint32_t>(hardware() + 24) & kHardwareBusyBit) != 0) {
        loop_back_edge(0x0C03D79C);
        const uint32_t now = call::tmr_read_counter0();
        if (static_cast<int32_t>(call::tmr_read_counter0_diff(start, now)) > static_cast<int32_t>(kTimeoutLong)) break;
    }
    bus::store<uint32_t>(hardware() + 24, 0);
    bus::store<uint32_t>(hardware() + 20, 0);
    bus::store<uint32_t>(hardware() + 16, 0);
    bus::store<uint32_t>(hardware() + 140, kHardwareKey);
    bus::store<uint32_t>(hardware() + 128, 0xC3500000);
    bus::store<uint32_t>(hardware() + 4, 0x0CFF0000);
    start = call::tmr_read_counter0();
    while ((bus::load<uint32_t>(hardware() + 24) & kHardwareBusyBit) != 0) {
        loop_back_edge(0x0C03D7F4);
        const uint32_t now = call::tmr_read_counter0();
        if (static_cast<int32_t>(call::tmr_read_counter0_diff(start,
                                                              now)) > static_cast<int32_t>(kTimeoutShort)) return 0;
    }
    return 0;
}

// maple_clear_ram_region @0C031088: with interrupts masked, clears the DMA control bits 12 and 13, removes the four
// interrupt handles, waits for the hardware to go idle and clears the 576-byte region. Returns the status register
// the mask restore wrote.
uint32_t clear_ram_region() {
    const uint32_t savedMask = interrupt_mask();
    set_interrupt_mask(15);
    bus::store<uint32_t>(kDmaControl, bus::load<uint32_t>(kDmaControl) & kDmaControlMask);
    call::util_cb_remove_masked(bus::load<uint32_t>(kHandleTable + 12));
    call::util_cb_remove_masked(bus::load<uint32_t>(kHandleTable + 16));
    call::util_cb_remove_masked(bus::load<uint32_t>(kHandleTable + 8));
    call::util_cb_remove_masked(bus::load<uint32_t>(kHandleTable + 4));
    call::maple_timer_wait_counter();
    call::mem_set_bytes(kDmaRegion, 0, kDmaRegionBytes);
    return set_interrupt_mask(savedMask & 15);
}

// maple_scan_all_ports @0C03D194(ports, buffers, sendBuffer, count): the driver set-up. Points the context pointer at
// the context block, stores and aligns the two DMA buffer words, resets the rings, clears the buffer and status
// tables, assigns each of the `count` ports (the words of `ports`) the buffer named by the same entry of
// `buffers` (aligned, uncached) and its +1024 twin, marks the ports present ('r' for the four ports 0, 6, 12 and
// 18, 'e' for the others), asks the ports of the command-1 table for their device information and sets the ready
// words. Returns 0.
uint32_t start_driver(uint32_t ports, uint32_t buffers, uint32_t sendBuffer, uint32_t count) {
    uint32_t keptPorts = ports;
    uint32_t keptBuffers = buffers;
    bus::store<uint32_t>(kMapleContextPointer, kContextBase);
    uint32_t context = kContextBase;
    bus::store<uint32_t>(context + kOffsetSendBuffer, sendBuffer);
    bus::store<uint32_t>(context + kOffsetReceiveBuffer, keptBuffers);
    // Round the two DMA buffer words up to the alignment, then mark them uncached.
    bus::store<uint32_t>(context + kOffsetSendBuffer, align_buffer(bus::load<uint32_t>(context + kOffsetSendBuffer)));
    bus::store<uint32_t>(context + kOffsetReceiveBuffer, align_buffer(bus::load<uint32_t>(context + kOffsetReceiveBuffer)));
    bus::store<uint32_t>(context + kOffsetSendBuffer, bus::load<uint32_t>(context + kOffsetSendBuffer) | kMaplePort);
    bus::store<uint32_t>(context + kOffsetReceiveBuffer, bus::load<uint32_t>(context + kOffsetReceiveBuffer) | kMaplePort);
    call::maple_reset_ports_and_rings();
    context = bus::load<uint32_t>(kMapleContextPointer);   // every access of the original reloads the global
    for (uint32_t i = 0;;) {
        bus::store<uint32_t>(context + kOffsetBufferTable + 4 * i, 0);
        bus::store<uint32_t>(context + kOffsetBufferTable + 4 * i + 96, 0);
        if (++i >= kPortCount) break;
        loop_back_edge(0x0C03D21C);
    }
    const uint32_t savedPorts = keptPorts;
    keptPorts = savedPorts;
    keptBuffers = keptBuffers;
    if (static_cast<int32_t>(count) > 0) {
        for (uint32_t i = 0;;) {
            uint32_t buffer = keptBuffers;
            keptBuffers = buffer + 4;
            buffer = bus::load<uint32_t>(buffer);
            if ((buffer & (kAlign - 1)) != 0) buffer = (buffer + kAlign) & ~(kAlign - 1);
            const uint32_t portsCursor = keptPorts;
            buffer |= kMaplePort;
            ++i;
            keptPorts = portsCursor + 4;
            const uint32_t port = bus::load<uint32_t>(portsCursor);
            const uint32_t slot = context + kOffsetBufferTable + (port << 2);
            bus::store<uint32_t>(slot, buffer);
            bus::store<uint32_t>(slot + 96, buffer + kBufferStride);
            if (static_cast<int32_t>(i) >= static_cast<int32_t>(count)) break;
            loop_back_edge(0x0C03D24A);
        }
    }
    bus::store<uint32_t>(context + kOffsetReceiveCopy, bus::load<uint32_t>(context + kOffsetSendBuffer));
    bus::store<uint32_t>(context + kOffsetReceiveEnd, (count << 10) + bus::load<uint32_t>(context + kOffsetSendBuffer));
    bus::store<uint32_t>(context + kOffsetReceiveStart, bus::load<uint32_t>(context + kOffsetReceiveCopy));
    for (uint32_t i = 0;;) {
        bus::store<uint8_t>(context + kOffsetPortActive + i, 0);
        if (++i >= kPortCount) break;
        loop_back_edge(0x0C03D2BC);
    }
    uint32_t cursor = savedPorts;
    if (static_cast<int32_t>(count) > 0) {
        for (uint32_t i = 0;;) {
            const uint32_t port = bus::load<uint32_t>(cursor);
            cursor += 4;
            const bool controllerPort = port == 0 || port == 6 || port == 12 || port == 18;
            bus::store<uint8_t>(context + kOffsetPortActive + port, static_cast<uint8_t>(controllerPort ? kActiveByte : kPresentByte));
            if (static_cast<int32_t>(++i) >= static_cast<int32_t>(count)) break;
            loop_back_edge(0x0C03D2D8);
        }
    }
    for (uint32_t i = 0;;) {
        const uint32_t port = bus::load<uint32_t>(kCmd1PortTable + 4 * i);
        if (bus::load<int8_t>(context + kOffsetPortActive + port) != 0) {
            call::maple_cmd_send_cmd1(bus::load<uint32_t>(kCmd1PortTable + 4 * i));
            context = bus::load<uint32_t>(kMapleContextPointer);
        }
        if (++i >= kCmd1PortCount) break;
        loop_back_edge(0x0C03D33E);
    }
    static_cast<uint32_t>(call::maple_set_done_flag());
    context = bus::load<uint32_t>(kMapleContextPointer);
    bus::store<uint32_t>(context + kOffsetFlag, 1);
    uint32_t hardware = bus::load<uint32_t>(context + kOffsetHardware);
    bus::store<uint32_t>(hardware + 140, kHardwareKey);
    hardware = bus::load<uint32_t>(context + kOffsetHardware);
    bus::store<uint32_t>(hardware + 16, 0);
    hardware = bus::load<uint32_t>(context + kOffsetHardware);
    bus::store<uint32_t>(hardware + 128, bus::load<uint32_t>(context + kOffsetConfigA) | bus::load<uint32_t>(context + kOffsetConfigB));
    hardware = bus::load<uint32_t>(context + kOffsetHardware);
    bus::store<uint32_t>(hardware + 20, 1);
    return 0;
}

// maple_set_context_init_irq_off @0C030BEE(ports, buffers, sendBuffer, count): runs the driver set-up with
// interrupts masked, snapshots the ports, flags the driver as started and restores the mask. Returns what the
// set-up returned.
uint32_t start_driver_masked(uint32_t ports, uint32_t buffers, uint32_t sendBuffer, uint32_t count) {
    uint32_t keptCount = count;
    const uint32_t interruptMask = interrupt_mask();
    set_interrupt_mask(15);
    call::maple_init_state();
    const uint32_t result = call::maple_scan_all_ports(ports, buffers,
                                                sendBuffer, keptCount);
    keptCount = result;
    call::maple_snapshot_ports();
    bus::store<uint32_t>(kReadyFlagWord, 1);
    set_interrupt_mask(interruptMask & 15);
    return keptCount;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D914, maple_ctx_store_10c0, game::input::store_context_10c0)
VS2_GAME_FUNCTION(0x0C03D988, maple_ctx_store_10c8, game::input::store_context_10c8)
VS2_GAME_FUNCTION(0x0C03D948, maple_ctx_store_10cc, game::input::store_context_10cc)
VS2_GAME_FUNCTION(0x0C03D95C, maple_ctx_store_10d0, game::input::store_context_10d0)
VS2_GAME_FUNCTION(0x0C03D99C, maple_ctx_store_10d8, game::input::store_context_10d8)
VS2_GAME_FUNCTION(0x0C03D9D4, maple_ctx_store_10dc, game::input::store_context_10dc)
VS2_GAME_FUNCTION(0x0C03D9E8, maple_ctx_store_0fac, game::input::store_context_0fac)
VS2_GAME_FUNCTION(0x0C03DA1E, maple_ctx_store_0fbc, game::input::store_context_0fbc)
VS2_GAME_FUNCTION(0x0C03D9B0, maple_ctx_store_10e0, game::input::store_context_10e0_pair)
VS2_GAME_FUNCTION(0x0C03D88E, maple_ctx_at_offset, game::input::context_entry_address)
VS2_GAME_FUNCTION(0x0C03D970, maple_read_two_globals, game::input::read_two_globals)
VS2_GAME_FUNCTION(0x0C031800, maple_cmd_common_prepare, game::input::prepare_command_record)
VS2_GAME_FUNCTION(0x0C03EB50, maple_send_command_0xfc, game::input::send_command_0xfc)
VS2_GAME_FUNCTION(0x0C031A30, maple_cmd_send_cmd10_checked, game::input::send_cmd10_checked)
VS2_GAME_FUNCTION(0x0C03D77C, maple_timer_wait_counter, game::input::wait_for_hardware_idle)
VS2_GAME_FUNCTION(0x0C031088, maple_clear_ram_region, game::input::clear_ram_region)
VS2_GAME_FUNCTION(0x0C03D194, maple_scan_all_ports, game::input::start_driver)
VS2_GAME_FUNCTION(0x0C030BEE, maple_set_context_init_irq_off, game::input::start_driver_masked)
