// Resetting the scene's ring of models.
#include "abi.h"

namespace vs2::game::competition {

// scene_model_ring_reset_all (context in r14): clears the sprite layers' flags, the six slots and the scene's asset
// handles, reloads the fixed hud entry, updates asset slot 24, resets the option record named by the word at
// 0C2D8C18, and counts one more in the context's record (the halfword at +14 of the record at context +52).
void model_ring_reset_all(ContextPointer context) {
    constexpr uint32_t kClearLayerFlags = 0x0C0E9070;   // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kInitSixSlots = 0x0C0EC0FC;      // util_init_six_slots()
    constexpr uint32_t kReleaseHandles = 0x0C0A85F0;    // asset_release_scene_handles()
    constexpr uint32_t kLoadFixedEntry = 0x0C11697E;    // hud_load_fixed_entry()
    constexpr uint32_t kSlotUpdate = 0x0C0EC33C;        // asset_slot_update(slot)
    constexpr uint32_t kResetOption = 0x0C084ACC;       // ai_reset_option_record(record)
    constexpr uint32_t kOptionRecord = 0x0C2D8C18;
    constexpr uint32_t kSlotRing = 24, kCtxRecord = 52, kCounter = 14;
    call_game(kClearLayerFlags);
    call_game(kInitSixSlots);
    call_game(kReleaseHandles);
    call_game(kLoadFixedEntry);
    call_game(kSlotUpdate, kSlotRing);
    call_game(kResetOption, load<uint32_t>(kOptionRecord));
    const uint32_t record = load<uint32_t>(context.address + kCtxRecord);
    store<uint16_t>(record + kCounter, static_cast<uint16_t>(load<uint16_t>(record + kCounter) + 1));
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0988AC, scene_model_ring_reset_all, game::competition::model_ring_reset_all)
