// Sound-driver voice slots and the command ring shared with the sound CPU.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

constexpr uint32_t kBusyWord = 0xA0800098;  // nonzero while the sound CPU still works on a command
constexpr uint32_t kLimitWord = 0xA0800088;  // upper limit for the summed slot sizes

// Twelve 12-byte slot records: word 0 is the slot value (-1 when free),
// word 1 a running position, word 2 the byte count.
constexpr uint32_t kSlotTable = 0x0C1B1838;
constexpr int kSlotCount = 12;
constexpr uint32_t kSlotStride = 12;
constexpr uint32_t kSlotOffsetMask = 0xFF;  // the original masks the byte offset to 8 bits
constexpr uint32_t kFreeSlot = 0xFFFFFFFF;

constexpr uint32_t kTotalBytes = 0x0C1B1750;  // sum of the byte counts of all assigned slots
constexpr uint32_t kSlotsLocked = 0x0C1B1758;  // nonzero: slots may not be changed
constexpr uint32_t kDefaultPosition = 0x0C1B1744;  // word used as the start position when no earlier slot is assigned

// Slot values are mirrored into two register banks of the sound CPU.
constexpr uint32_t kMirrorLow = 0xA0800060;  // slots 0..7, one word each
constexpr uint32_t kMirrorHigh = 0xA0800500;  // slots 8..11
constexpr int kLowMirrorSlots = 8;

// Name check used when a slot is claimed from a file header.
constexpr uint32_t kExpectedTag = 0x0C12A2AE;  // four bytes ("DTPK") every header must begin with
constexpr int kTagLength = 4;
constexpr uint32_t kHeaderSizeOffset = 8;

// Command ring (written by the game, read by the sound CPU).
constexpr uint32_t kRingLock = 0x0C1B1738;  // word: -1 while a producer is inside
constexpr uint32_t kRingWritePointer = 0x0C1B173C;  // word: next free ring address
constexpr uint32_t kRingEnd = 0xA0800500;
constexpr uint32_t kRingStart = 0xA0800400;
constexpr uint32_t kRingCommandMask = 0x0080;

uint32_t slot_address(int32_t index) {
    return kSlotTable + ((static_cast<uint32_t>(index) * kSlotStride) & kSlotOffsetMask);
}

uint32_t mirror_address(int32_t index) {
    if (index < kLowMirrorSlots) return kMirrorLow + 4 * static_cast<uint32_t>(index);
    return kMirrorHigh + 4 * static_cast<uint32_t>(index - kLowMirrorSlots);
}

// A sound slot: +0 value (kFreeSlot when unassigned), +4 position, +8 byte count.
class SoundSlot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t value() const { return bus::load<uint32_t>(at(0)); }
    void set_value(uint32_t v) const { bus::store<uint32_t>(at(0), v); }
    uint32_t position() const { return bus::load<uint32_t>(at(4)); }
    void set_position(uint32_t v) const { bus::store<uint32_t>(at(4), v); }
    uint32_t byte_count() const { return bus::load<uint32_t>(at(8)); }
    void set_byte_count(int32_t v) const { bus::store<int32_t>(at(8), v); }
};

}  // namespace

// 1 while the sound CPU's command word is nonzero.
int poll_busy() { return bus::load<uint32_t>(kBusyWord) != 0 ? 1 : 0; }

// Checks that header `name` can be assigned slot `index`. Returns 0 when it
// can, -1 for a bad index, -2 for a wrong tag, -3 when the slot is taken,
// -4 when the header's size would exceed the limit and -5 when slots are locked.
int check_slot_header(uint32_t name, int32_t index) {
    if (index < 0 || index >= kSlotCount) return -1;
    uint32_t expected = kExpectedTag;
    uint32_t actual = name;
    for (int i = 0; i < kTagLength; ++i) {
        const int8_t e = bus::load<int8_t>(expected++);
        const int8_t a = bus::load<int8_t>(actual++);
        if (a != e) return -2;
    }
    if (SoundSlot(slot_address(index)).value() != kFreeSlot) return -3;
    const int32_t size = bus::load<int32_t>(name + kHeaderSizeOffset);
    const int32_t limit = bus::load<int32_t>(kLimitWord);
    const int32_t total = bus::load<int32_t>(kTotalBytes);
    if (static_cast<int32_t>(static_cast<uint32_t>(size) + static_cast<uint32_t>(total)) > limit) return -4;
    if (bus::load<uint32_t>(kSlotsLocked) != 0) return -5;
    return 0;
}

// Claims slot `index` with `value` and `byte_count` bytes. The new slot's
// position continues after the nearest earlier assigned slot (position +
// byte count), or starts at the default position. Writes the summed byte
// count of the later assigned slots (after they were moved on by
// `byte_count`) to *later_total and returns the new slot's position.
int32_t slot_assign(int32_t index, uint32_t value, int32_t byte_count, uint32_t& later_total) {
    bus::store<uint32_t>(kTotalBytes, bus::load<uint32_t>(kTotalBytes) + static_cast<uint32_t>(byte_count));
    const SoundSlot slot(slot_address(index));
    slot.set_value(value);
    slot.set_byte_count(byte_count);
    bus::store<uint32_t>(mirror_address(index), value);

    uint32_t position = 0;
    for (int32_t i = index - 1; i >= 0; --i) {
        const SoundSlot earlier(slot_address(i));
        if (earlier.value() == kFreeSlot) continue;
        position = earlier.position() + earlier.byte_count();
        break;
    }
    if (position == 0) position = bus::load<uint32_t>(kDefaultPosition);
    slot.set_position(position);

    uint32_t moved = 0;
    for (int32_t i = index + 1; i < kSlotCount; ++i) {
        const SoundSlot later(slot_address(i));
        if (later.value() == kFreeSlot) continue;
        later.set_position(later.position() + static_cast<uint32_t>(byte_count));
        moved += later.byte_count();
    }
    later_total = moved;
    return static_cast<int32_t>(position);
}

// Slot state: -1 invalid index, -2 free, -3 while slots are locked, else 0.
int slot_status(int32_t index) {
    if (index < 0 || index >= kSlotCount) return -1;
    if (SoundSlot(slot_address(index)).value() == kFreeSlot) return -2;
    if (bus::load<uint32_t>(kSlotsLocked) != 0) return -3;
    return 0;
}

// Frees slot `index` (whose size was `byte_count`) and moves every later
// assigned slot's position back by that amount. Stores the later slots'
// summed byte count at `later_total` and returns the first later slot's
// previous position (0 if none).
uint32_t slot_release(int32_t index, uint32_t byte_count, uint32_t& later_total) {
    bus::store<uint32_t>(kTotalBytes, bus::load<uint32_t>(kTotalBytes) - byte_count);
    SoundSlot(slot_address(index)).set_value(kFreeSlot);
    bus::store<uint32_t>(mirror_address(index), kFreeSlot);

    uint32_t sum = 0;
    uint32_t first_position = 0;
    for (int32_t i = index + 1; i < kSlotCount; ++i) {
        const SoundSlot later(slot_address(i));
        if (later.value() == kFreeSlot) continue;
        if (first_position == 0) first_position = later.position();
        later.set_position(later.position() - byte_count);
        sum += later.byte_count();
    }
    later_total = sum;
    return first_position;
}

// Appends a command word to the ring shared with the sound CPU. Returns 0 on
// success, -1 when the ring is full, -2 when the command lacks the required
// bit and -3 when another producer holds the ring.
int queue_command(uint32_t command) {
    if (bus::load<uint32_t>(kRingLock) != 0) return -3;
    bus::store<uint32_t>(kRingLock, 0xFFFFFFFF);
    int result = 0;
    if ((kRingCommandMask & command) == 0) {
        result = -2;
    } else {
        const uint32_t slot = bus::load<uint32_t>(kRingWritePointer);
        if (bus::load<uint32_t>(slot) != 0) {
            result = -1;
        } else {
            const uint32_t next = bus::load<uint32_t>(kRingWritePointer) + 4;
            bus::store<uint32_t>(kRingWritePointer, next);
            bus::store<uint32_t>(next - 4, command);
            if (bus::load<uint32_t>(kRingWritePointer) == kRingEnd) bus::store<uint32_t>(kRingWritePointer, kRingStart);
        }
    }
    bus::store<uint32_t>(kRingLock, 0);
    return result;
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C02E0B4, snd_poll_busy, game::sound::poll_busy)
VS2_GAME_FUNCTION(0x0C02E0C6, snd_check_slot_header, game::sound::check_slot_header)
VS2_GAME_FUNCTION(0x0C02E15C, snd_slot_assign, game::sound::slot_assign)
VS2_GAME_FUNCTION(0x0C02E23A, snd_slot_status, game::sound::slot_status)
VS2_GAME_FUNCTION(0x0C02E274, snd_slot_release, game::sound::slot_release)
VS2_GAME_FUNCTION(0x0C02EC34, snd_queue_command, game::sound::queue_command)
