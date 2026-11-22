// Initialisation of the effect record at 0C2E1DC4 (the record type tag 0x70AE, its hooks and its state bytes).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kRecordTypeTag = 0x70AE;   // stored at +4

}  // namespace

// Resets an effect record: runs the two (empty) hooks around setting its type tag, then 0C0CBF40 on it, and
// clears the state bytes at +9 and +8. Returns 0.
int32_t effect_record_reset(uint32_t record) {
    constexpr uint32_t kBeforeHook = 0x0C116BA4,
                       kAfterHook = 0x0C116BA8;   // effect_record_reset_before_hook_noop / _0c116ba8
    constexpr uint32_t kResetBody = 0x0C0CBF40;
    constexpr uint32_t kFrameBytes = 8;   // saved r13 and pr
    GuestFrame frame(kFrameBytes);
    call_game(kBeforeHook, record);
    const EffectRecord effect(record);
    effect.set_type_tag(kRecordTypeTag);
    call_game(kAfterHook, record);
    call_game(kResetBody, record);
    effect.set_state_0x09(0);
    effect.set_state_0x08(0);
    return 0;
}

// Points the current-effect global (0C2E1F50) at the record at 0C2E1DC4 and resets it (through the global).
void effect_record_init() {
    constexpr uint32_t kCurrentEffect = 0x0C2E1F50, kEffectRecord = 0x0C2E1DC4;
    constexpr uint32_t kReset = 0x0C0CBE90;   // effect_record_reset above
    constexpr uint32_t kFrameBytes = 8;       // saved pr and a local
    store<uint32_t>(kCurrentEffect, kEffectRecord);
    GuestFrame frame(kFrameBytes);
    call_game(kReset, load<uint32_t>(kCurrentEffect), 0u);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0CBE74, effect_record_init, game::gfx::effect_record_init)
VS2_GAME_FUNCTION(0x0C0CBE90, effect_record_reset, game::gfx::effect_record_reset)
