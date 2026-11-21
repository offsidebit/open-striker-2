// Views of the objects the match code reaches through its "current object"
// register.
//
// The match controller (the context pointer given to many match functions)
// holds, among other things, a pointer at +0x0C to the match record, a pointer
// at +0x34 to the match state and an array of team records from +0x4C. The
// match record has a mode byte at +0x08, a header, and from +0x24 a table of
// 0x24-byte slot records indexed by a byte (the first two slots are the two
// sides). Field names are descriptive where the use is clear and neutral
// elsewhere; the function that established each offset is noted in brackets.
#pragma once
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

// Address of statistics entry `index` (0x28 bytes) of `team` (team.cpp).
uint32_t team_stat_address(uint32_t team, uint32_t index);

// One 0x24-byte slot record of the match record's table.
class SlotRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // Offsets used for stores.
    static constexpr uint32_t kCounter = 0x0E;      // u8 per-side counter, capped at 99
    static constexpr uint32_t kByte12 = 0x12;       // u8, set by set_slot_field_36
    static constexpr uint32_t kFlags = 0x1C;        // u32, bit 0 tested [slot_flag_check]
    static constexpr uint32_t kHold = 0x20;         // u32, result of slot_is_hold

    int8_t flag_7() const { return load<int8_t>(at(0x07)); }            // [slot_can_act]
    int8_t state() const { return load<int8_t>(at(0x08)); }             // state code [get_slot_state, slot_can_act]
    int8_t state_2() const { return load<int8_t>(at(0x0A)); }           // second state code [get_slot_state]
    uint8_t counter() const { return load<uint8_t>(at(kCounter)); }
    uint8_t value_16() const { return load<uint8_t>(at(0x10)); }        // [slot_timing_check]
    uint8_t value_17() const { return load<uint8_t>(at(0x11)); }        // [slot_timing_check]
    uint8_t byte_18() const { return load<uint8_t>(at(0x18)); }         // zero while the side is free
    uint32_t flags() const { return load<uint32_t>(at(kFlags)); }
};

// The match record, found through the controller's +0x0C.
class MatchRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    explicit MatchRecord(ContextPointer context) : GuestRecord(load<uint32_t>(context.address + 0x0C)) {}

    int8_t mode() const { return load<int8_t>(at(0x08)); }              // 0, 1 or other
    int8_t current_slot() const { return load<int8_t>(at(0x0A)); }
    uint8_t team() const { return load<uint8_t>(at(0x0B)); }            // row of the team statistics table
    static constexpr uint32_t kLeadFlag = 0x0C;       // u8 [swap_team_leader]
    static constexpr uint32_t kStoredIndex = 0x0D;    // u8, 0..4 [clamp_slot_index]
    uint8_t active_slot() const { return load<uint8_t>(at(0x23)); }     // [get_slot_state]
    uint32_t slot_at(uint32_t index) const { return at(0x24) + 0x24 * index; }
    SlotRecord slot(uint32_t index) const { return SlotRecord(slot_at(index)); }
};

// The match controller itself.
class MatchContext : public GuestRecord {
public:
    explicit MatchContext(ContextPointer context) : GuestRecord(context.address) {}
    uint32_t match_state() const { return load<uint32_t>(at(0x34)); }   // record with s16 fields at +4 and +0x10
    uint32_t team(uint32_t index) const { return load<uint32_t>(at(0x4C + 4 * index)); }
    // The 22 player records: a table of pointers from +0xC4.
    uint32_t player(uint32_t index) const { return load<uint32_t>(at(0xC4 + 4 * index)); }
};

}  // namespace vs2::game::match
