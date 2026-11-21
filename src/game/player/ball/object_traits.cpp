// Object-kind traits: every object of the context's object array has a kind byte (+17) that selects a 4-byte row of
// the trait table at 0C12BF10. The routines here read the two-bit field 8 bits below the top of a row.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTraitTable = 0x0C12BF10;
constexpr uint32_t kTraitField = 0x0802;     // bitfield descriptor: 8 bits from the top, 2 bits wide
constexpr uint32_t kObjectKind = 17;         // u8 of an object
constexpr uint32_t kTraitDeferred = 2;       // the row of the AI's own target object decides instead

uint32_t trait_row(const MatchContext& ctx, uint32_t objectIndex) {
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * objectIndex);
    return kTraitTable + 4 * static_cast<uint32_t>(load<uint8_t>(object + kObjectKind));
}

}  // namespace

// 1 when the player's object has a non-zero trait, 0 when it is zero. A trait of 2 defers to the object the AI record
// names at +0x300 (an object index); AI objects 67..70 always give 1.
int32_t player_object_trait_set(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerObjectIndex = 68;  // s16
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiObjectIndex = 0x300;   // s16, used zero-extended
    constexpr uint32_t kFirstAlwaysSet = 67, kLastAlwaysSet = 70;
    const MatchContext ctx(context);
    const int32_t ownIndex = load<int16_t>(player + kPlayerObjectIndex);
    uint32_t row = trait_row(ctx, static_cast<uint32_t>(ownIndex));
    const uint32_t aiObject = load<uint16_t>(load<uint32_t>(player + kPlayerAi) + kAiObjectIndex);
    if (aiObject >= kFirstAlwaysSet && aiObject <= kLastAlwaysSet) return 1;
    if (bitfield_extract_u32(row, kTraitField) == kTraitDeferred) row = trait_row(ctx, aiObject);
    return bitfield_extract_u32(row, kTraitField) == 0 ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BD338, player_object_trait_set, game::player::player_object_trait_set)
