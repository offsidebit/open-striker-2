// Per-bank slot tables of the sound system: registering and releasing the
// slot lists of two sound records, and two thin command wrappers.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

// Two sets of base-index tables (one entry per sound id, indexed by the
// first selector); `mode` picks the table set. -1 means "no slots".
constexpr uint32_t kFirstTableMode0 = 0x0C17E6B0;
constexpr uint32_t kFirstTableMode1 = 0x0C17E7F0;
constexpr uint32_t kSecondTableMode0 = 0x0C17E750;
constexpr uint32_t kSecondTableMode1 = 0x0C17E888;
constexpr uint32_t kNoSlots = 0xFFFFFFFF;
constexpr uint32_t kReleaseFlagWord = 0x0C1A0918;  // cleared when the first record of mode 1 is released

constexpr uint32_t kCommandResultWord = 0x0C362298;  // cleared before the stop-all command is sent
constexpr uint32_t kSlotTableInsert = 0x0C1158B8;  // (slot index, slot descriptor)
constexpr uint32_t kSlotTableClear = 0x0C1158E6;   // (slot index)
constexpr uint32_t kSoundCommand = 0x0C124A2C;
constexpr uint32_t kVoiceCommand = 0x0C02E956;

// Sound record fields.

constexpr uint32_t kStopAllCommand = 0x70000009;
constexpr uint32_t kVoiceCommandSetA = 0x000800A0;
constexpr uint32_t kVoiceCommandSetB = 0x000900A0;

// A sound record: slot descriptor count and the address of the descriptor list.
class SoundRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t slot_count() const { return load<uint16_t>(at(12)); }
    uint32_t slot_list() const { return load<uint32_t>(at(16)); }
};

uint32_t first_table(uint32_t mode) { return mode == 0 ? kFirstTableMode0 : kFirstTableMode1; }
uint32_t second_table(uint32_t mode) { return mode == 0 ? kSecondTableMode0 : kSecondTableMode1; }

// Inserts the record's slot descriptors into consecutive slot-table entries
// starting at `base`.
void insert_record_slots(uint32_t base, uint32_t record, uint32_t list) {
    for (int32_t i = 0; i < static_cast<int32_t>(SoundRecord(record).slot_count()); ++i) {
        const uint32_t descriptor = load<uint32_t>(list + 4 * static_cast<uint32_t>(i));
        call_game<uint32_t>(kSlotTableInsert, base + static_cast<uint32_t>(i), descriptor);
    }
}

}  // namespace

// Registers the slot descriptors of two sound records at the base indices
// the selector picks in the mode's tables (entries of -1 are skipped).
void register_record_slots(uint32_t first, uint32_t second, uint32_t selector, uint32_t mode) {
    GuestFrame frame(36);
    const uint32_t offset = selector << 2;
    const uint32_t first_list = SoundRecord(first).slot_list();
    const uint32_t first_base = load<uint32_t>(first_table(mode) + offset);
    if (first_base != kNoSlots) insert_record_slots(first_base, first, first_list);
    const uint32_t second_list = SoundRecord(second).slot_list();
    const uint32_t second_base = load<uint32_t>(second_table(mode) + offset);
    if (second_base != kNoSlots) insert_record_slots(second_base, second, second_list);
}

// Clears the slot-table entries of two sound records (each only when given).
// Releasing the first record in mode 1 also clears the release flag.
void release_record_slots(uint32_t first, uint32_t second, uint32_t selector, uint32_t mode) {
    GuestFrame frame(36);
    if (selector == kNoSlots) return;
    const uint32_t offset = selector << 2;
    if (first != 0) {
        uint32_t slot;
        if (mode == 1) {
            slot = load<uint32_t>(kFirstTableMode1 + offset);
            store<uint32_t>(kReleaseFlagWord, 0);
        } else {
            slot = load<uint32_t>(kFirstTableMode0 + offset);
        }
        for (int32_t i = 0; i < static_cast<int32_t>(SoundRecord(first).slot_count()); ++i) {
            const uint32_t current = slot;
            ++slot;
            call_game<void>(kSlotTableClear, current);
        }
    }
    if (second != 0) {
        uint32_t slot = load<uint32_t>((mode == 1 ? kSecondTableMode1 : kSecondTableMode0) + offset);
        for (int32_t i = 0; i < static_cast<int32_t>(SoundRecord(second).slot_count()); ++i) {
            const uint32_t current = slot;
            ++slot;
            call_game<void>(kSlotTableClear, current);
        }
    }
}

// Sends the "stop everything" sound command with no argument (the remaining
// argument registers are forwarded untouched).
uint32_t send_stop_all_command(uint32_t, uint32_t, uint32_t c, uint32_t d) {
    store<uint32_t>(kCommandResultWord, 0);
    return tail_call_game<uint32_t>(kSoundCommand, kStopAllCommand, 0u, c, d);
}

// Selector 0 or 1 sends a voice command for channel set A or B with no
// arguments; any other selector does nothing and returns the selector.
uint32_t send_voice_set_command(uint32_t selector) {
    if (selector == 0) return tail_call_game<uint32_t>(kVoiceCommand, 0u, kVoiceCommandSetA, 0u);
    if (selector == 1) return tail_call_game<uint32_t>(kVoiceCommand, 0u, kVoiceCommandSetB, 0u);
    return selector;
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C115D8A, snd_slots_register, game::sound::register_record_slots)
VS2_GAME_FUNCTION(0x0C115E44, snd_slots_release, game::sound::release_record_slots)
VS2_GAME_FUNCTION(0x0C115F5A, snd_send_stop_all, game::sound::send_stop_all_command)
VS2_GAME_FUNCTION(0x0C12436C, snd_send_voice_set, game::sound::send_voice_set_command)
