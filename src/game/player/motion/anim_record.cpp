// Animation record selection of the player code.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordEntry = 4;      // word in an object: pointer to its descriptor
constexpr uint32_t kEntryAnimBase = 24;   // word in a descriptor: base of its 60-byte animation records
constexpr uint32_t kRecordSize = 60;
constexpr uint32_t kPlayerSlotIndex = 14; // s8 in a player: index into the match context's table at +84
constexpr uint32_t kObjectNormal = 2768, kObjectAlternate = 2772;  // byte offsets into the context's object array

// The animation records of an object: the base its descriptor names.
uint32_t anim_base(uint32_t object) { return load<uint32_t>(load<uint32_t>(object + kRecordEntry) + kEntryAnimBase); }

}  // namespace

// Address of the animation record a player uses for `target` (an object) in `mode`; `owner` points at a word naming
// the object whose type byte (+17) steers the lookup in mode 0. `player` supplies the per-slot state record (the
// context's table at +84, indexed by the player's byte +14). Mode 0 picks among the fixed 60-byte records by type
// (71, 73, 75, 84 and the ids 694 and 856 are special), the other modes index the two tables at 0x0C192F20 and
// 0x0C192F24 or use fixed offsets (+300, +1380, +2820, +60).
uint32_t player_select_anim_record(uint32_t owner, uint32_t player, uint32_t target, uint32_t mode_arg,
                                   ContextPointer context) {
    constexpr uint32_t kSlotTable = 84;
    constexpr uint32_t kSlotFlag22 = 22, kSlotFlag36 = 36, kSlotFlag81 = 81, kSlotFirstFlag = 14, kSlotSecondFlag = 15;
    constexpr uint32_t kSlotKind = 17, kSlotSub = 18, kSlotWord24 = 24, kSlotRefresh = 46, kSlotRow = 144;
    constexpr uint32_t kObjectType = 17, kObjectKind = 16, kObjectId = 0;
    constexpr uint32_t kPlayerId = 68, kPlayerFlags = 83, kPlayerOffset = 1136;
    constexpr uint32_t kRowMask = 511, kRowSize = 28, kRowBase = 152, kRowValue = 24;
    constexpr uint32_t kTableA = 0x0C192F20, kTableB = 0x0C192F24;
    constexpr float kOffsetLimit = 51.0f;
    constexpr uint8_t kType71 = 71, kType73 = 73, kType75 = 75, kType84 = 84;
    constexpr uint32_t kId694 = 694, kId856 = 856;
    const MatchContext ctx(context);
    const SavedMacl savedMacl;
    const int32_t slot_index = load<int8_t>(player + kPlayerSlotIndex);
    const uint32_t slot = load<uint32_t>(context.address + kSlotTable + 4 * static_cast<uint32_t>(slot_index));
    uint32_t base = anim_base(target);
    const uint32_t mode = mode_arg & 0xFF;
    const auto object_at = [&](uint32_t byte_offset) { return load<uint32_t>(ctx.object_array() + byte_offset); };

    if (mode == 0) {
        if (load<int8_t>(slot + kSlotFlag22) != 0) {
            if (load<uint8_t>(load<uint32_t>(owner) + kObjectType) == kType84) return base;
            base = anim_base(object_at(kObjectNormal));
            return base + (load<uint8_t>(load<uint32_t>(owner) + kObjectType) >= kType71 ? 2940 : 2880);
        }
        const uint8_t type = load<uint8_t>(target + kObjectType);
        if (type != kType71) {
            const bool redirected = load<uint8_t>(target + kObjectKind) == 19 || load<int16_t>(player + kPlayerId) == 1;
            if (!redirected) {
                if (type == 1) return base + kRecordSize * load<uint8_t>(slot + kSlotFirstFlag);
                if (type == kType75) {
                    if (load<uint32_t>(slot + kSlotFlag36) != 0) return base;
                    const bool zero = load<int8_t>(slot + kSlotFirstFlag) == 0;
                    if (load<uint32_t>(target + kObjectId) == kId694) return base + (zero ? 180 : 120);
                    return zero ? base + 120 : base;
                }
                if (load<uint32_t>(target + kObjectId) != kId856) return base;
                return load<uint32_t>(slot + kSlotFlag36) == 0 ? base + kRecordSize : base;
            }
            base = anim_base(object_at(type == kType73 ? kObjectNormal : kObjectAlternate));
        }
        const uint32_t first = load<uint8_t>(slot + kSlotFirstFlag);
        base += kRecordSize * first;
        if (first == 0) return base;
        return base + kRecordSize * load<uint8_t>(slot + kSlotSecondFlag);
    }

    if (load<uint8_t>(target + kObjectType) == kType75 || load<int8_t>(slot + kSlotFlag81) != 0) {
        return base + kRecordSize;
    }
    const uint32_t object = object_at(kObjectNormal);
    base = anim_base(object);
    const bool lone = load<uint32_t>(slot + kSlotWord24) == 0 || load<uint8_t>(slot + kSlotKind) != 5;
    base += (mode == 5 && lone) ? 300 : 1380;
    const uint32_t kind = load<uint8_t>(slot + kSlotKind);
    bool from_row = false;
    if (mode == 5 && load<int8_t>(slot + kSlotSub) == 0 && kind >= 1 && kind <= 3 &&
        kOffsetLimit > std::fabs(load<float>(player + kPlayerOffset))) {
        const uint32_t row = (load<uint32_t>(slot + kSlotRow) & kRowMask) * kRowSize;
        if (load<float>(row + ctx.world() + kRowBase + kRowValue) > 0.0f) {
            base += kRecordSize * (kind + load<uint32_t>(kTableB));
            from_row = true;
        }
    }
    if (!from_row) {
        const uint32_t table = load<uint32_t>(kTableA + 4 * load<uint8_t>(slot + kSlotSub));
        base += kRecordSize * (load<uint8_t>(slot + kSlotKind) + table);
    }
    if ((load<uint8_t>(player + kPlayerFlags) & 0x10) != 0 && mode == 6) {
        const uint32_t base_kind = load<uint8_t>(base + 2);
        if (base_kind >= 23 && base_kind <= 25) {
            store<uint8_t>(slot + kSlotRefresh, 0);
            base = anim_base(object) + 2820;
        }
    }
    return base;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EEB2E, player_select_anim_record, game::player::player_select_anim_record)
