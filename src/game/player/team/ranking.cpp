// Per-frame ranking of the players of a zone record: for two groups of three entries it keeps the players whose
// float (+1136) is highest, as (value, team slot) pairs.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// The record the ranking is kept in (the zone record). Offsets:
constexpr uint32_t kZoneFirstSlot = 4;     // word: first player slot examined
constexpr uint32_t kZoneLastSlot = 44;     // word: last player slot examined (inclusive)
constexpr uint32_t kZoneModeBeyond = 60;   // s8 mode used when the value is beyond the entry's threshold
constexpr uint32_t kZoneModeWithin = 61;   // s8 mode used otherwise
constexpr uint32_t kZoneScaleA = 72;       // float: first group's start value, scaled by 52.5
constexpr uint32_t kZoneScaleB = 76;       // float: second group's start value, scaled by 52.5
// Group A: values at +860 (best), +864, +868 with the team slots at +848, +852, +856; entered when the mode is 3.
// Group B: values at +836 (best), +840, +844 with the team slots at +824, +828, +832; entered when the mode is 2.
constexpr uint32_t kGroupAValue = 860, kGroupASlot = 848;
constexpr uint32_t kGroupBValue = 836, kGroupBSlot = 824;
constexpr uint32_t kEntryStride = 4;
constexpr int32_t kGroupAMode = 3, kGroupBMode = 2;
constexpr float kScale = 52.5f;

constexpr uint32_t kPlayerOwner = 3328;   // word: owner record
constexpr uint32_t kOwnerExcluded = 15;   // s8: 1 excludes the player
constexpr uint32_t kPlayerValue = 1136;   // float
constexpr uint32_t kPlayerTeamSlot = 12;  // s8

// True when `value` beats the entry's threshold and the mode selected by that comparison is `mode`.
bool enters(uint32_t zone, uint32_t valueAddress, float value, int32_t mode) {
    const float threshold = load<float>(zone + valueAddress);
    const int8_t selected = load<int8_t>(zone + (value > threshold ? kZoneModeBeyond : kZoneModeWithin));
    return selected == mode;
}

// Offset of entry `index` (0 = best) in a group whose first entry is at `base`.
uint32_t value_at(uint32_t base, uint32_t index) { return base + kEntryStride * index; }

// Tries to insert `value` of a player with team slot `slot` into a group of three, best first. The comparisons are made
// from the best entry downwards and stop at the first one that takes the value, shifting the weaker entries down.
void insert_ranked(uint32_t zone, uint32_t valueBase, uint32_t slotBase, int32_t mode, float value, int32_t slot) {
    // The weaker entries are shifted down before the new one is stored (same write order as the original).
    for (uint32_t index = 0; index < 3; ++index) {
        if (!enters(zone, value_at(valueBase, index), value, mode)) continue;
        if (index == 0) {
            store<float>(zone + value_at(valueBase, 2), load<float>(zone + value_at(valueBase, 1)));
            store<uint32_t>(zone + value_at(slotBase, 2), load<uint32_t>(zone + value_at(slotBase, 1)));
            store<float>(zone + value_at(valueBase, 1), load<float>(zone + value_at(valueBase, 0)));
            store<uint32_t>(zone + value_at(slotBase, 1), load<uint32_t>(zone + value_at(slotBase, 0)));
        } else if (index == 1) {
            store<float>(zone + value_at(valueBase, 2), load<float>(zone + value_at(valueBase, 1)));
            store<uint32_t>(zone + value_at(slotBase, 2), load<uint32_t>(zone + value_at(slotBase, 1)));
        }
        store<float>(zone + value_at(valueBase, index), value);
        store<uint32_t>(zone + value_at(slotBase, index), static_cast<uint32_t>(slot));
        return;
    }
}

}  // namespace

// Rebuilds both rankings of the zone record `zone` from the players in its slot range. Players whose owner has the
// exclusion byte 1 are skipped.
void rebuild_zone_rankings(uint32_t zone, ContextPointer context) {
    const MatchContext ctx(context);
    // Group A starts from the first slot (+4) in all three entries, group B from the last slot (+44).
    for (uint32_t i = 0; i < 3; ++i) {
        store<uint32_t>(zone + value_at(kGroupASlot, 2 - i), load<uint32_t>(zone + kZoneFirstSlot));
    }
    for (uint32_t i = 0; i < 3; ++i) {
        store<uint32_t>(zone + value_at(kGroupBSlot, 2 - i), load<uint32_t>(zone + kZoneLastSlot));
    }
    const float scaleA = load<float>(zone + kZoneScaleA) * kScale;
    for (uint32_t i = 0; i < 3; ++i) store<float>(zone + value_at(kGroupAValue, 2 - i), scaleA);
    const float scaleB = load<float>(zone + kZoneScaleB) * kScale;
    for (uint32_t i = 0; i < 3; ++i) store<float>(zone + value_at(kGroupBValue, 2 - i), scaleB);

    for (int32_t slot = static_cast<int32_t>(load<uint32_t>(zone + kZoneFirstSlot));
         !(slot > static_cast<int32_t>(load<uint32_t>(zone + kZoneLastSlot))); ++slot) {
        const uint32_t player = ctx.player(slot);
        const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
        if (load<int8_t>(owner + kOwnerExcluded) == 1) continue;
        const float value = load<float>(player + kPlayerValue);
        const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
        insert_ranked(zone, kGroupAValue, kGroupASlot, kGroupAMode, value, teamSlot);
        insert_ranked(zone, kGroupBValue, kGroupBSlot, kGroupBMode, value, teamSlot);
    }
}

// Draws `count` (at most 3) unit sprites in a row on the HUD, starting at x = 32 (or 592 when `rightSide` is non-zero),
// 24 units apart (to the left for the right side). Does nothing in the match modes 14, 27 and 9.
void hud_draw_unit_row(uint32_t rightSide, uint32_t count, ContextPointer context) {
    constexpr uint32_t kCtxModeRecord = 52;
    constexpr uint32_t kModeValue = 16;
    constexpr int32_t kModeA = 14, kModeB = 27, kModeC = 9;
    constexpr int32_t kMaxCount = 3;
    constexpr int32_t kLeftStart = 4, kRightStart = 74;  // x start in eighths
    constexpr int32_t kStepLeft = 3, kStepRight = -3;
    constexpr uint32_t kSpriteId = 19256;
    constexpr uint32_t kWordGet = 0x0C12251A;     // engine_word_0c362308_get() -> the word at 0x0C362308
    constexpr uint32_t kDrawSprite = 0x0C0ED110;  // hud_draw_unit_sprite(id, x, y, scale)
    constexpr uint32_t kSavedBytes = 40;          // five saved registers, two floats, return address, MACL, one local
    const float kScale = float_from_bits(0x3B007357);

    const int32_t mode = load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeValue);
    if (mode == kModeA || mode == kModeB || mode == kModeC) return;
    int32_t n = static_cast<int32_t>(count);
    if (!(n > 0)) return;
    if (n > kMaxCount) n = kMaxCount;
    const GuestFrame frame(kSavedBytes);
    const int32_t start = rightSide == 0 ? kLeftStart : kRightStart;
    const int32_t step = rightSide == 0 ? kStepLeft : kStepRight;
    store<uint32_t>(frame[0], static_cast<uint32_t>(start));
    const uint32_t word = call_game<uint32_t>(kWordGet);
    // x advances by 8 * step per sprite; y is derived from the engine word.
    int32_t x = 8 * start;
    const int32_t advance = 8 * step;
    const float y = static_cast<float>(static_cast<int32_t>(8 * (word + 51) - 4));
    for (int32_t i = 0; i < n; ++i) {
        call_game<void>(kDrawSprite, kSpriteId, static_cast<float>(x), y, kScale);
        x += advance;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FF4D8, player_rebuild_zone_rankings, game::player::rebuild_zone_rankings)
VS2_GAME_FUNCTION(0x0C0E8DA6, hud_draw_unit_row, game::player::hud_draw_unit_row)
