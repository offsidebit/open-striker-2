// Animation key records for AI action codes: the key address for codes 57..61, 52..55 and 126.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAiAction = 0xC7;     // u8 in the AI record: the action code
constexpr uint32_t kKeySize = 0x3C;      // bytes per animation key record
constexpr uint32_t kRecordAnims = 0x04;  // word in an animation owner record: address of its animation table

}  // namespace

// The animation keys for action codes 57..61 (consecutive key records after the third table entry of `owner`), or
// that entry itself for other codes.
uint32_t player_anim_ptr_actions_57_61(uint32_t ai, uint32_t /*unused*/, uint32_t owner) {
    constexpr uint32_t kEntry = 8;
    constexpr uint8_t kFirst = 57, kLast = 61;
    const uint32_t base = load<uint32_t>(load<uint32_t>(owner + kRecordAnims) + kEntry);
    const uint8_t action = load<uint8_t>(ai + kAiAction);
    if (action >= kFirst && action <= kLast) return base + kKeySize * (action - kFirst + 1);
    return base;
}

// The animation keys for action codes 52..55 (after the second table entry of `owner`), or that entry itself.
uint32_t player_anim_ptr_actions_52_55(uint32_t ai, uint32_t /*unused*/, uint32_t owner) {
    constexpr uint32_t kEntry = 4;
    constexpr uint8_t kFirst = 52, kLast = 55;
    const uint32_t base = load<uint32_t>(load<uint32_t>(owner + kRecordAnims) + kEntry);
    const uint8_t action = load<uint8_t>(ai + kAiAction);
    if (action >= kFirst && action <= kLast) return base + kKeySize * (action - kFirst + 1);
    return base;
}

// The animation keys of the shared object (object 1 of the context's object array, its table entry at +0x10), two
// key records on for action code 126.
uint32_t player_anim_ptr_action_7e(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kSharedObject = 1;
    constexpr uint32_t kEntry = 0x10;
    constexpr uint8_t kAction = 126;
    const MatchContext ctx(context);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * kSharedObject);
    const uint32_t base = load<uint32_t>(load<uint32_t>(object + kRecordAnims) + kEntry);
    return load<uint8_t>(ai + kAiAction) == kAction ? base + 2 * kKeySize : base;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EE9DC, player_anim_ptr_actions_57_61, game::player::player_anim_ptr_actions_57_61)
VS2_GAME_FUNCTION(0x0C0EE9A8, player_anim_ptr_actions_52_55, game::player::player_anim_ptr_actions_52_55)
VS2_GAME_FUNCTION(0x0C0ED920, player_anim_ptr_action_7e, game::player::player_anim_ptr_action_7e)
