// Object tables and randomised slot positions.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kRandomFloat = 0x0C10AA1C;  // float in [0, 1]

// Position slot (rand_init_slot_pos).
constexpr uint32_t kSlotPositionX = 0;     // float
constexpr uint32_t kSlotPositionY = 4;     // float
constexpr uint32_t kSlotPositionZ = 8;     // float
constexpr uint32_t kSlotFlagA = 12;        // byte
constexpr uint32_t kSlotFlagB = 13;        // byte
constexpr float kPositionXBase = -20.0f;
constexpr float kPositionXRange = 40.0f;
constexpr float kPositionZ = 57.0f;
constexpr float kPositionYBase = 3.0f;
constexpr float kPositionYRange = 4.0f;

// Object pointer table (one pointer per object, 168-byte objects).
constexpr uint32_t kObjectPoolA = 0x0C134E68;          // objects used when the id list names the slot
constexpr uint32_t kIdList = 0x0C135060;               // halfwords, ascending ids of the objects taken from the first pool
constexpr uint32_t kObjectPoolBHolder = 0x0C2CB0E4;    // word: address of the second object pool
constexpr uint32_t kObjectSize = 168;
constexpr uint32_t kObjectCount = 929;
constexpr uint32_t kObjectTableOffset = 56;            // word in the context object: address of the pointer table

}  // namespace

// Gives a slot a random position: x in [-20, 20], z fixed at 57, y in [3, 7],
// then sets the two flag bytes to 0 and 1.
void init_slot_position(uint32_t slot) {
    GuestFrame frame(8);
    const float x = call_game<float>(kRandomFloat) * kPositionXRange + kPositionXBase;
    store<float>(slot + kSlotPositionX, x);
    store<float>(slot + kSlotPositionZ, kPositionZ);
    const float y = call_game<float>(kRandomFloat) * kPositionYRange + kPositionYBase;
    store<float>(slot + kSlotPositionY, y);
    store<uint8_t>(slot + kSlotFlagA, 0);
    store<uint8_t>(slot + kSlotFlagB, 1);
}

// Fills the object's pointer table: entry i points into the first pool when
// i is the next id in the id list, otherwise into the second pool at the
// same index.
void build_object_pointer_table(ContextPointer object) {
    uint32_t list_position = 0;
    for (uint32_t index = 0; (index & 0xFFFF) < kObjectCount; ++index) {
        const uint32_t listed_id = load<uint16_t>(kIdList + ((list_position & 0xFFFF) << 1));
        uint32_t pointer;
        if ((index & 0xFFFF) == listed_id) {
            pointer = (kObjectSize * (list_position & 0xFFFF)) + kObjectPoolA;
            ++list_position;
        } else {
            pointer = load<uint32_t>(kObjectPoolBHolder) + kObjectSize * (index & 0xFFFF);
        }
        store<uint32_t>(load<uint32_t>(object.address + kObjectTableOffset) + ((index & 0xFFFF) << 2), pointer);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C08F38E, rand_init_slot_pos, game::engine::init_slot_position)
VS2_GAME_FUNCTION(0x0C0A4984, util_build_object_table, game::engine::build_object_pointer_table)
