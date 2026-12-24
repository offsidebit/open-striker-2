// Record views of the input rewrites: the Maple bus context, the controller slot records and the pad
// status/summary records. Offsets are bytes from the start of the record in game memory.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::input {

// Global word holding the address of the Maple context.
constexpr uint32_t kMapleContextPointer = 0x0C1C01C4;

// The Maple driver's context block. Only the fields the rewrites touch are named.
class MapleContext : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // The context the global pointer designates (one load of the pointer word).
    static MapleContext current() { return MapleContext(bus::load<uint32_t>(kMapleContextPointer)); }

    uint32_t status_word() const { return bus::load<uint32_t>(at(0x0FB0)); }          // status read back by callers
    void set_busy_flag(uint32_t v) const { bus::store<uint32_t>(at(0x0FC0), v); }  // set to 1 when the bus is marked busy
    uint32_t ring_pointer() const { return bus::load<uint32_t>(at(0x0FCC)); }  // current ring write pointer
    void set_ring_pointer(uint32_t v) const { bus::store<uint32_t>(at(0x0FCC), v); }
    uint32_t ring_count() const { return bus::load<uint32_t>(at(0x0FD8)); }  // entries written by the previous advance
    void set_ring_count(uint32_t v) const { bus::store<uint32_t>(at(0x0FD8), v); }
    uint32_t ring_total() const { return bus::load<uint32_t>(at(0x0FDC)); }  // running total of bytes advanced
    void set_ring_total(uint32_t v) const { bus::store<uint32_t>(at(0x0FDC), v); }
    uint32_t byte_order_flag() const { return bus::load<uint32_t>(at(0x10C4)); }  // 1 when frames are byte-reversed
    void set_byte_order_flag(uint32_t v) const { bus::store<uint32_t>(at(0x10C4), v); }
    void set_dma_base(uint32_t v) const { bus::store<uint32_t>(at(0x10F4), v); }  // DMA register base
    // 24 port records of 44 bytes from +40, and 120-byte request records from +1100.
    void set_stop_flag(uint32_t v) const { bus::store<uint32_t>(at(4032), v); }  // also the "ready" flag set by init
    uint32_t send_buffer() const { return bus::load<uint32_t>(at(4036)); }  // DMA buffers (32-byte aligned, uncached)
    uint32_t send_buffer_address() const { return at(4036); }
    uint32_t receive_buffer_address() const { return at(4040); }
    uint32_t port_active(uint32_t port) const { return bus::load<uint8_t>(at(3984 + port)); }  // byte per port
    int32_t port_active_signed(uint32_t port) const { return bus::load<int8_t>(at(3984 + port)); }
    uint32_t config_source_b() const { return bus::load<uint32_t>(at(4288)); }  // ORed into the configuration block
    uint32_t config_source_a() const { return bus::load<uint32_t>(at(4304)); }
    uint32_t ring_pending() const { return bus::load<uint32_t>(at(4324)); }  // ring entries still to advance over
    uint32_t poll_pending() const { return bus::load<uint32_t>(at(4328)); }  // nonzero: poll must run after a command
    uint32_t stop_flag() const { return bus::load<uint32_t>(at(4032)); }  // nonzero: the driver is stopped
    uint32_t dma_state() const { return bus::load<uint32_t>(at(4340)); }  // address of the DMA state block
    uint32_t port_table() const { return at(40); }
    uint32_t request_table() const { return at(1100); }
};

// A 44-byte port record of the context table (the part snapshotted into the shadow table).
class MaplePortRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint8_t byte(uint32_t offset) const { return bus::load<uint8_t>(at(offset)); }  // +0..3 and +8..11
    uint32_t request() const { return bus::load<uint8_t>(at(4)); }  // requested command code
    int32_t busy() const { return bus::load<int8_t>(at(6)); }  // nonzero while a command is in flight
    uint32_t word_16() const { return bus::load<uint32_t>(at(16)); }
    uint32_t word_20() const { return bus::load<uint32_t>(at(20)); }
};

// A 24-byte entry of the shadow copy of the port table.
class MaplePortShadow : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_byte(uint32_t offset, uint8_t v) const { bus::store<uint8_t>(at(offset), v); }  // +0..3 and +4..7
    void set_word_8(uint32_t v) const { bus::store<uint32_t>(at(8), v); }
    void set_word_12(uint32_t v) const { bus::store<uint32_t>(at(12), v); }
};

// Controller status record cleared by pad_fill_status (44 bytes).
class PadStatus : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_word_0(uint32_t v) const { bus::store<uint32_t>(at(0), v); }
    void set_word_4(uint32_t v) const { bus::store<uint32_t>(at(4), v); }
    void set_marker_8(uint32_t v) const { bus::store<uint32_t>(at(8), v); }
    void set_marker_12(uint32_t v) const { bus::store<uint32_t>(at(12), v); }
    void set_marker_16(uint32_t v) const { bus::store<uint32_t>(at(16), v); }
    void set_marker_20(uint32_t v) const { bus::store<uint32_t>(at(20), v); }
    void set_half(uint32_t offset, uint16_t v) const { bus::store<uint16_t>(at(offset), v); }  // +24..+34
    void set_tag(uint32_t v) const { bus::store<uint32_t>(at(36), v); }
    void set_word_40(uint32_t v) const { bus::store<uint32_t>(at(40), v); }
};

// A device status record: +4 status byte (also the code byte of a frame), +8..+11 the status word's bytes,
// +20 the word derived from the first byte.
class PadDeviceRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint8_t status_code() const { return bus::load<uint8_t>(at(4)); }
    void set_status_byte(uint32_t index, uint8_t v) const { bus::store<uint8_t>(at(8 + index), v); }
    uint8_t first_status_byte() const { return bus::load<uint8_t>(at(8)); }
    void set_derived_word(uint32_t v) const { bus::store<uint32_t>(at(20), v); }
};

// A Maple reply frame: +7 command, +8 code; byte 0 receives the "attached" result.
class PadFrame : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint8_t command() const { return bus::load<uint8_t>(at(7)); }
    uint8_t code() const { return bus::load<uint8_t>(at(8)); }
    void set_attached(uint8_t v) const { bus::store<uint8_t>(at(0), v); }
};

// A controller slot record (52 bytes).
class PadSlot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t capabilities() const { return bus::load<uint32_t>(at(4)); }
    uint32_t word_8() const { return bus::load<uint32_t>(at(8)); }
    uint32_t word_16() const { return bus::load<uint32_t>(at(16)); }
    uint32_t word_20() const { return bus::load<uint32_t>(at(20)); }
    uint16_t half(uint32_t offset) const { return bus::load<uint16_t>(at(offset)); }  // analog fields at +24..+30
};

// A 40-byte port summary record.
class PortSummary : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_capability_class(uint32_t v) const { bus::store<uint32_t>(at(0), v); }
    void set_capability_class_signed(int32_t v) const { bus::store<int32_t>(at(0), v); }
    uint32_t class_bits() const { return bus::load<uint32_t>(at(4)); }
    void set_class_bits(uint32_t v) const { bus::store<uint32_t>(at(4), v); }
    void set_capabilities(uint32_t v) const { bus::store<uint32_t>(at(8), v); }
    void set_word_12(uint32_t v) const { bus::store<uint32_t>(at(12), v); }
    void set_word_16(uint32_t v) const { bus::store<uint32_t>(at(16), v); }
    void set_word_20(uint32_t v) const { bus::store<uint32_t>(at(20), v); }
    void set_half(uint32_t offset, uint16_t v) const { bus::store<uint16_t>(at(offset), v); }  // analog halfwords
};

// The three info bytes a device reports (kdDevGetFD result).
class DeviceInfoBytes : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t byte(uint32_t index) const { return bus::load<uint8_t>(at(index)); }
};

// Output of port_read_info_a: five halfwords (decoded from the info bytes).
class DeviceInfoHalves : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_first(uint16_t v) const { bus::store<uint16_t>(at(0), v); }  // byte0 + 1
    void set_second(uint16_t v) const { bus::store<uint16_t>(at(2), v); }  // (byte1 + 1) * 32
    void set_third(uint16_t v) const { bus::store<uint16_t>(at(4), v); }  // high nibble of byte2
    void set_fourth(uint16_t v) const { bus::store<uint16_t>(at(6), v); }  // low nibble of byte2
    void set_fifth(uint16_t v) const { bus::store<uint16_t>(at(8), v); }  // bit 7 of byte3
};

// Output of port_read_info_b: three halfwords then two bytes.
class DeviceInfoRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_first(uint16_t v) const { bus::store<uint16_t>(at(0), v); }  // byte0 + 1
    void set_second(uint16_t v) const { bus::store<uint16_t>(at(2), v); }  // (byte1 + 1) * 32
    void set_third(uint16_t v) const { bus::store<uint16_t>(at(4), v); }  // high nibble of byte2
    void set_fourth(uint8_t v) const { bus::store<uint8_t>(at(6), v); }  // bits 6-7 of byte3
    void set_fifth(uint8_t v) const { bus::store<uint8_t>(at(7), v); }  // bit 5 of byte3
};

// The configuration block the context points to (same record as the DMA state, +4036..).
class MapleConfig : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_enabled(uint32_t v) const { bus::store<uint32_t>(at(20), v); }
    void set_zero(uint32_t v) const { bus::store<uint32_t>(at(16), v); }
    void set_flags(uint32_t v) const { bus::store<uint32_t>(at(128), v); }
    void set_signature(uint32_t v) const { bus::store<uint32_t>(at(140), v); }
};

// DMA state block the context points to: +4 command buffer address, +24 enable word (bit 0 = active).
class MapleDmaState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t enable() const { return bus::load<uint32_t>(at(24)); }
    void set_command_buffer(uint32_t v) const { bus::store<uint32_t>(at(4), v); }
    void set_enable(uint32_t v) const { bus::store<uint32_t>(at(24), v); }
};

// A port's decoded input state (output of parse_status_block).
class PadInputRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t features() const { return bus::load<uint32_t>(at(4)); }  // bit mask: which analog values exist
    void set_buttons(uint32_t v) const { bus::store<uint32_t>(at(8), v); }
    void set_analog(uint32_t index, uint16_t v) const {
        bus::store<uint16_t>(at(24 + 2 * index), v);
    }  // one per analog value
};

}  // namespace vs2::game::input
