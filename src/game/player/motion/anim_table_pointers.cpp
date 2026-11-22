// Animation table pointers of an object's descriptor. Both are entries of the zero-terminated handler lists at
// 0C199E90.., beside player_select_anim_record, whose third argument is an object; these read only that object.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kObjectDescriptor = 4;  // word in an object: pointer to its descriptor
constexpr uint32_t kDescriptorTable4 = 4;  // words in a descriptor: animation table pointers
constexpr uint32_t kDescriptorTable8 = 8;

uint32_t descriptor_word(uint32_t object, uint32_t offset) {
    return load<uint32_t>(load<uint32_t>(object + kObjectDescriptor) + offset);
}

}  // namespace

// player_anim_table_ptr_4 @0C0EEB22
uint32_t anim_table_pointer_4(uint32_t /*owner*/, uint32_t /*player*/, uint32_t object) {
    return descriptor_word(object, kDescriptorTable4);
}

// player_anim_table_ptr_8 @0C0EEB28
uint32_t anim_table_pointer_8(uint32_t /*owner*/, uint32_t /*player*/, uint32_t object) {
    return descriptor_word(object, kDescriptorTable8);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EEB22, player_anim_table_ptr_4, game::player::anim_table_pointer_4)
VS2_GAME_FUNCTION(0x0C0EEB28, player_anim_table_ptr_8, game::player::anim_table_pointer_8)
