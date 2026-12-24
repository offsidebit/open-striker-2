// Maple bus (controller port) context helpers.
//
// The Maple driver keeps one context block whose address is held in a global
// word (kContextPointer). Only the fields these helpers touch are named.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kBusyByteHolder = 0x0C052610;  // word: address of a byte cleared when the bus is marked busy
constexpr uint32_t kPortStride = 44;              // the context's port table: 24 ports
constexpr uint32_t kRequestStride = 120;          // the context's request table

constexpr uint32_t kRingFillValue = 0x0700;
constexpr uint32_t kRingDoneBit = 0x80000000;
constexpr uint32_t kAddressMask28 = 0x0FFFFFFF;
constexpr uint32_t kMapleDmaRegisters = 0xA05F6C00;
constexpr uint32_t kAsicInterruptStatus = 0xA05F6900;  // ASIC normal interrupt status
constexpr uint32_t kMapleInterruptBit = 0x1000;

// Shadow copy of the port table: 24 entries of 24 bytes.
constexpr uint32_t kPortShadow = 0x0C1B1A58;
constexpr uint32_t kShadowStride = 24;
constexpr int kPortCount = 24;

MapleContext context() { return MapleContext::current(); }

// Byte offset of record `index` in a table of `stride`-byte records. The game multiplies with
// muls.w and sign-extends the low 16 bits of the product, so large offsets wrap like the original.
uint32_t record_offset(uint32_t index, uint32_t stride) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(multiply_s16(index, stride))));
}

}  // namespace

// Writes bit 0x1000 to the ASIC interrupt status register, acknowledging it.
void ack_asic_interrupt() { bus::store<uint32_t>(kAsicInterruptStatus, kMapleInterruptBit); }

// The handler of the second ASIC interrupt source of the Maple driver (2592): counts the interrupt in the driver's
// counters (word +24, and the halfword +52 of the frame buffer in use, 0C1B1F1C), then acknowledges it by writing
// bit 0x2000 to the ASIC interrupt status register.
void count_asic_interrupt() {
    constexpr uint32_t kCounters = 0x0C1B1C98;
    constexpr uint32_t kInterruptCount = 24, kBufferCounts = 52;   // a word; one halfword per frame buffer
    constexpr uint32_t kCurrentBuffer = 0x0C1B1F1C;               // word: the frame buffer in use
    constexpr uint32_t kSecondInterruptBit = 0x2000;
    bus::store<uint32_t>(kCounters + kInterruptCount, bus::load<uint32_t>(kCounters + kInterruptCount) + 1);
    const uint32_t count = kCounters + kBufferCounts + (bus::load<uint32_t>(kCurrentBuffer) << 1);
    bus::store<uint16_t>(count, static_cast<uint16_t>(bus::load<uint16_t>(count) + 1));
    bus::store<uint32_t>(kAsicInterruptStatus, kSecondInterruptBit);
}

// Copies the interesting parts of every port record of the context into the
// shadow table: bytes +0..3 and +8..11 and words +16 and +20.
void snapshot_ports() {
    uint32_t source_address = context().port_table();
    uint32_t shadow_address = kPortShadow;
    for (int port = 0; port < kPortCount; ++port) {
        const MaplePortRecord source(source_address);
        const MaplePortShadow shadow(shadow_address);
        for (uint32_t i = 0; i < 4; ++i) shadow.set_byte(i, source.byte(i));
        shadow.set_word_8(source.word_16());
        for (uint32_t i = 0; i < 4; ++i) shadow.set_byte(4 + i, source.byte(8 + i));
        shadow.set_word_12(source.word_20());
        shadow_address += kShadowStride;
        source_address += kPortStride;
    }
}

// Address of entry `index` of the shadow table (the offset is truncated to 16 bits, as the original does).
uint32_t shadow_port_entry(uint32_t index) {
    const int16_t offset = static_cast<int16_t>(index * kShadowStride);
    return static_cast<uint32_t>(static_cast<int32_t>(offset)) + kPortShadow;
}

// Marks the bus busy: sets the busy word and clears the byte the holder points to.
int set_busy_flag() {
    context().set_busy_flag(1);
    bus::store<uint8_t>(bus::load<uint32_t>(kBusyByteHolder), 0);
    return 0;
}

void set_byte_order_flag(uint32_t value) { context().set_byte_order_flag(value & 1); }

uint32_t status_word() { return context().status_word(); }

// Moves the ring pointer on by the previous entry count (in words), fills
// `count` words at the new position with a marker, and records the count.
int ring_advance(int32_t count) {
    const uint32_t previous = context().ring_count();
    context().set_ring_pointer(context().ring_pointer() + previous * 4);
    uint32_t fill = context().ring_pointer();
    for (int32_t i = 0; i < count; ++i, fill += 4) bus::store<uint32_t>(fill, kRingFillValue);
    context().set_ring_count(static_cast<uint32_t>(count));
    context().set_ring_total(context().ring_total() + static_cast<uint32_t>(count) * 4);
    return 0;
}

// Sets the done bit in the word the ring pointer designates.
int set_done_flag() {
    const uint32_t word = context().ring_pointer();
    bus::store<uint32_t>(word, bus::load<uint32_t>(word) | kRingDoneBit);
    return 0;
}

// Stores `value` in `count` consecutive words from `address`; returns `count`.
// (Despite the earlier name, nothing here waits.)
int32_t fill_words(uint32_t address, uint32_t value, int32_t count) {
    for (int32_t i = 0; i < count; ++i, address += 4) bus::store<uint32_t>(address, value);
    return count;
}

uint32_t mask_to_28_bits(uint32_t address) { return kAddressMask28 & address; }

// Device record `index` of the context's port table (44-byte records from +40).
uint32_t device_entry(uint32_t index) { return context().port_table() + record_offset(index, kPortStride); }

// Request record `index` of the context (120-byte records from +1100).
uint32_t request_entry(uint32_t index) { return context().request_table() + record_offset(index, kRequestStride); }

void set_dma_base() { context().set_dma_base(kMapleDmaRegisters); }

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C030A1C, hw_ack_asic_irq_0x1000, game::input::ack_asic_interrupt)
VS2_GAME_FUNCTION(0x0C030A24, hw_counter_bump_store_halfword, game::input::count_asic_interrupt)
VS2_GAME_FUNCTION(0x0C030A46, maple_snapshot_ports, game::input::snapshot_ports)
VS2_GAME_FUNCTION(0x0C0310EE, maple_get_port_entry, game::input::shadow_port_entry)
VS2_GAME_FUNCTION(0x0C03D6C4, maple_set_busy_flag, game::input::set_busy_flag)
VS2_GAME_FUNCTION(0x0C03D930, maple_set_flag_10c4, game::input::set_byte_order_flag)
VS2_GAME_FUNCTION(0x0C03DA14, maple_get_status_word, game::input::status_word)
VS2_GAME_FUNCTION(0x0C03DCB4, maple_ring_advance, game::input::ring_advance)
VS2_GAME_FUNCTION(0x0C03EC9C, maple_set_done_flag, game::input::set_done_flag)
VS2_GAME_FUNCTION(0x0C03ECB0, maple_fill_words, game::input::fill_words)
VS2_GAME_FUNCTION(0x0C03ECC6, maple_mask_addr_28, game::input::mask_to_28_bits)
VS2_GAME_FUNCTION(0x0C03ECD0, maple_set_dma_base, game::input::set_dma_base)
VS2_GAME_FUNCTION(0x0C03D868, maple_get_device_entry, game::input::device_entry)
VS2_GAME_FUNCTION(0x0C03D87A, maple_get_request_entry, game::input::request_entry)
