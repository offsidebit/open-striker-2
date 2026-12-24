// Record views of the input rewrites: the controller slot records and the pad
// status/summary records. Offsets are bytes from the start of the record in game memory.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::input {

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
