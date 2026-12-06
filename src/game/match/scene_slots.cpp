// Small helpers of the match scenes' slot handling: the countdown that releases a scene slot (and its variant that
// only re-selects it), the scene's 16-bit counter, the stub that sets match phase 12, the free of the 18403 sprite,
// the character code a slot's sprite index stands for and the fill of a slot's records.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSceneRecordPointer = 52;       // context +52: the scene record
constexpr uint32_t kSceneCountdown = 28;           // record +28: frames until the slot is released
constexpr uint32_t kSceneCounter = 14;             // record +14: 16-bit counter
constexpr uint32_t kCountdownStart = 20;

constexpr uint32_t kFreeSprite = 0x0C0E9D4C;       // hud_free_sprite_18403()
constexpr uint32_t kClearFlag0All = 0x0C122C3C;    // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kReleaseAssets = 0x0C0EC45C;    // asset_group_release_all(group)
constexpr uint32_t kSelectSlot = 0x0C09A972;       // match_select_slot(slot)
constexpr uint32_t kSetPhase = 0x0C0A4A48;         // match_set_phase(phase)
constexpr uint32_t kSpriteFreeAtPosition = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kSlotIndexHelper = 0x0C0AB866;  // hud_slot_sprite_index_helper(slot) -> sprite index
constexpr uint32_t kFillRecord = 0x0C02FCC8;       // util_fill_record_wrap(record, source)

constexpr uint32_t kSpriteLayerCount = 4;
constexpr uint32_t kAssetGroup = 27;
constexpr uint32_t kPhaseCode = 12;
constexpr uint32_t kFreedSpriteRecord = 0x0C1A59EA;   // record {.., +4 width byte, +5 height byte}
constexpr uint32_t kFreedSpriteId = 18403;
constexpr uint32_t kSlotRecordTable = 0x0C135324;     // four 4-byte entries
constexpr uint32_t kSlotRecordOffset = 120;
constexpr uint32_t kSlotRecordCount = 4;

}  // namespace

// match_scene_release_slot @0C097DAC: counts the scene slot's countdown down; when it was 0, frees the 18403 sprite,
// clears the flag of sprite layers 0..3, releases asset group 27, selects slot 0 and restarts the countdown at 20.
void release_scene_slot(ContextPointer context) {
    GuestFrame frame(8);   // r13 and pr
    uint32_t record = load<uint32_t>(context.address + kSceneRecordPointer);
    const uint32_t countdown = load<uint32_t>(record + kSceneCountdown);
    store<uint32_t>(record + kSceneCountdown, countdown - 1);
    if (countdown == 0) {
        call_game(kFreeSprite);
        for (uint32_t layer = 0; layer < kSpriteLayerCount; ++layer) call_game(kClearFlag0All, layer);
        call_game(kReleaseAssets, kAssetGroup);
        call_game(kSelectSlot, 0u);
        record = load<uint32_t>(context.address + kSceneRecordPointer);
        store<uint32_t>(record + kSceneCountdown, kCountdownStart);
    }
}

// match_scene_select_slot_pair @0C0981D0: the same countdown, releasing nothing but selecting slot 0 at zero.
void count_down_scene_slot(ContextPointer context) {
    GuestFrame frame(4);   // pr
    uint32_t record = load<uint32_t>(context.address + kSceneRecordPointer);
    const uint32_t countdown = load<uint32_t>(record + kSceneCountdown);
    store<uint32_t>(record + kSceneCountdown, countdown - 1);
    if (countdown == 0) {
        call_game(kSelectSlot, 0u);
        record = load<uint32_t>(context.address + kSceneRecordPointer);
        store<uint32_t>(record + kSceneCountdown, kCountdownStart);
    }
}

// match_scene_counter_bump @0C0988A2: increments the scene record's 16-bit counter.
void bump_scene_counter(ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + kSceneRecordPointer);
    store<uint16_t>(record + kSceneCounter, static_cast<uint16_t>(load<uint16_t>(record + kSceneCounter) + 1));
}

// match_set_phase_12_thunk @0C0A7F78: jumps to match_set_phase with phase 12.
void set_phase_12() { tail_call_game(kSetPhase, kPhaseCode); }

// hud_free_sprite_18403 @0C0E9D4C: jumps to sprite_layer_free_at_position for layer 0 and sprite 18403, at the centre
// of the 80 x 60 area the sprite record at 0C1A59EA leaves around its width and height bytes (each half
// rounded towards zero). The record's address is left in the word below the stack pointer, as the original does.
void free_sprite_18403() {
    {
        GuestFrame scratch(4);
        store<uint32_t>(scratch[0], kFreedSpriteRecord);
    }
    int32_t y = 60 - static_cast<int32_t>(load<uint8_t>(kFreedSpriteRecord + 5));
    int32_t x = 80 - static_cast<int32_t>(load<uint8_t>(kFreedSpriteRecord + 4));
    y = (y + (0 > y ? 1 : 0)) >> 1;
    x = (x + (0 > x ? 1 : 0)) >> 1;
    tail_call_game(kSpriteFreeAtPosition, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kFreedSpriteId);
}

// hud_slot_sprite_index_set @0C0AB87C(slot): the character code of the slot's sprite index (from the helper): the
// index + 65 below 26 (a letter); 26 gives 46, 27 gives 33, 28 gives 60 and 29 and anything above give 38.
uint32_t slot_sprite_code(uint32_t slot) {
    GuestFrame frame(4);   // pr
    const uint32_t index = call_game<uint32_t>(kSlotIndexHelper, slot);
    if (static_cast<int32_t>(index) < 26) return index + 65;
    switch (index) {
        case 26: return 46;
        case 27: return 33;
        case 28: return 60;
        default: return 38;   // 29 and everything else
    }
}

// match_slot_record_fill @0C0AB8F2(slot): fills the slot's record (at +120) from each of the four source entries
// in turn until one of the fills returns 0; returns 1 then, 0 when none did.
uint32_t fill_slot_records(uint32_t slot) {
    GuestFrame frame(28);   // r13..r9, pr and the slot
    store<uint32_t>(frame[0], slot);
    uint32_t found = 0;
    for (uint32_t index = 0;;) {
        const uint32_t result = call_game<uint32_t>(kFillRecord, load<uint32_t>(frame[0]) + kSlotRecordOffset,
                                                    kSlotRecordTable + (index << 2));
        ++index;
        if (result == 0) found = 1;
        if (found != 0) break;
        if (static_cast<int32_t>(index) >= static_cast<int32_t>(kSlotRecordCount)) break;
        loop_back_edge(0x0C0AB90E);
    }
    return found;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C097DAC, match_scene_release_slot, game::match::release_scene_slot)
VS2_GAME_FUNCTION(0x0C0981D0, match_scene_select_slot_pair, game::match::count_down_scene_slot)
VS2_GAME_FUNCTION(0x0C0988A2, match_scene_counter_bump, game::match::bump_scene_counter)
VS2_GAME_FUNCTION(0x0C0A7F78, match_set_phase_12_thunk, game::match::set_phase_12)
VS2_GAME_FUNCTION(0x0C0E9D4C, hud_free_sprite_18403, game::match::free_sprite_18403)
VS2_GAME_FUNCTION(0x0C0AB87C, hud_slot_sprite_index_set, game::match::slot_sprite_code)
VS2_GAME_FUNCTION(0x0C0AB8F2, match_slot_record_fill, game::match::fill_slot_records)
