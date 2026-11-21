// Initialisation of the 26 fixed-size slots of the object pool.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kSlotTemplates = 0x0C19A318;   // 26 templates of 16 bytes
constexpr uint32_t kSlotTemplateCount = 26;
constexpr uint32_t kTemplateBytes = 16;
constexpr uint32_t kSlotsOffset = 0xADE4;         // first slot, relative to the work area
constexpr uint32_t kSlotStride = 4096;
constexpr uint32_t kAfterInit = 0x0C0DA320;       // takes the address of the last slot

// Template layout.
constexpr uint32_t kTemplateWord0 = 0;
constexpr uint32_t kTemplateWord1 = 4;
constexpr uint32_t kTemplateByte = 8;
constexpr uint32_t kTemplateBackPointer = 12;     // address of a word that receives the slot's address

// Slot layout.
constexpr uint32_t kSlotWord0 = 0;
constexpr uint32_t kSlotWord1 = 4;
constexpr uint32_t kSlotByte = 12;

}  // namespace

// Copies each template's two words and flag byte into its slot of the work area (4096 bytes apart), stores
// the slot's address through the template's back pointer, then tail-calls the follow-up step with the
// address of the last slot.
uint32_t init_slot_table(ContextPointer work_area) {
    uint32_t slot = work_area.address + kSlotsOffset;
    uint32_t source = kSlotTemplates;
    for (uint32_t i = 0; i < kSlotTemplateCount; ++i, source += kTemplateBytes, slot += kSlotStride) {
        store<uint32_t>(slot + kSlotWord0, load<uint32_t>(source + kTemplateWord0));
        store<uint32_t>(slot + kSlotWord1, load<uint32_t>(source + kTemplateWord1));
        store<uint8_t>(slot + kSlotByte, load<uint8_t>(source + kTemplateByte));
        store<uint32_t>(load<uint32_t>(source + kTemplateBackPointer), slot);
    }
    return tail_call_game<uint32_t>(kAfterInit, slot - kSlotStride);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10A8DC, init_slot_table, game::engine::init_slot_table)
