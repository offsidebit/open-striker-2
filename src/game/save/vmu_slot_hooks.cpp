// The VMU slot records' two callback fields: one loop stores the same callback in all eight 128-byte records.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotRecords = 0x0C1B2550;   // 8 records of 128 bytes (vmu.cpp)
constexpr uint32_t kSlotCount = 8, kSlotBytes = 128;
constexpr uint32_t kHookField = 116, kSecondHookField = 120;

uint32_t set_field_in_all_slots(uint32_t field, uint32_t callback, uint32_t loopHead) {
    uint32_t record = kSlotRecords;
    for (uint32_t slot = 1;; ++slot) {
        store<uint32_t>(record + field, callback);
        record += kSlotBytes;
        if (slot >= kSlotCount) break;
        loop_back_edge(loopHead);
    }
    return field;   // the original leaves the field offset in r0
}

}  // namespace

// vmu_slot_hook_set_all @0C032BF0: the callback of every slot, field +116.
uint32_t slot_hook_set_all(uint32_t callback) { return set_field_in_all_slots(kHookField, callback, 0x0C032BF8); }

// vmu_slot_second_hook_set_all @0C032C08: the second callback of every slot, field +120.
uint32_t slot_second_hook_set_all(uint32_t callback) {
    return set_field_in_all_slots(kSecondHookField, callback, 0x0C032C10);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C032BF0, vmu_slot_hook_set_all, game::save::slot_hook_set_all)
VS2_GAME_FUNCTION(0x0C032C08, vmu_slot_second_hook_set_all, game::save::slot_second_hook_set_all)
