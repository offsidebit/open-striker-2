// Picking a player's action code and recording its index for the match.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPickByAngle = 0x0C064B90;   // ai_pick_action_code_by_angle(player, other) -> code
constexpr uint32_t kPickCode = 0x0C064FE6;      // ai_pick_action_code(player, other) -> code
constexpr uint32_t kCodeToIndex = 0x0C065722;   // map_code_to_index(code) -> u8
constexpr uint32_t kIndexTable = 0x0C12BD94;    // u8 per index

constexpr uint32_t kPlayerId = 68;              // player record: s16, row of the context's type table
constexpr uint32_t kContextTypeTable = 56;      // context: address of a table of pointers, one per player id
constexpr uint32_t kTypeByte = 17;              // entry of that table: u8 type
constexpr uint32_t kAngleType = 16;
constexpr uint32_t kContextPlayBlock = 8;       // context: the play block
constexpr uint32_t kPlayCount = 136;            // play block: s8
constexpr uint32_t kPlayActionIndex = 132;      // play block: u32
constexpr uint32_t kFixedIndex = 210;

}  // namespace

// ai_pick_action_code_store_index: picks the action code of `player` against `other` - by angle for a player whose
// type byte is 16 - and stores in the play block's +132 the table 0C12BD94 entry for the code's index, or 210
// while the block's +136 is 1 or more. Returns the code. (The first argument is not used.)
int32_t pick_action_code_store_index(uint32_t /*unused*/, uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(20);   // r8, r12, r13, pr and `other`
    store<uint32_t>(frame[0], other);
    const uint32_t typeTable = load<uint32_t>(context.address + kContextTypeTable);
    const uint32_t entry = load<uint32_t>(typeTable + 4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerId)));
    const uint32_t type = load<uint8_t>(entry + kTypeByte);
    // The original calls the pickers with the type byte still in r0.
    g_cpu.r[0] = type;
    const int32_t code = call_game<int32_t>(type == kAngleType ? kPickByAngle : kPickCode, player,
                                            load<uint32_t>(frame[0]));
    const uint32_t play = load<uint32_t>(context.address + kContextPlayBlock);
    if (load<int8_t>(play + kPlayCount) >= 1) {
        store<uint32_t>(play + kPlayActionIndex, kFixedIndex);
    } else {
        const uint32_t target = load<uint32_t>(context.address + kContextPlayBlock) + kPlayActionIndex;
        const uint8_t index = static_cast<uint8_t>(call_game<uint32_t>(kCodeToIndex, static_cast<uint32_t>(code)));
        store<uint32_t>(target, load<uint8_t>(kIndexTable + index));
    }
    return code;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C065028, ai_pick_action_code_store_index, game::player::pick_action_code_store_index)
