// The closing step after a challenge's result: with the asset wait mode at -2 it shows the stats panels at countdown
// 320, sends cue 12 at 120 and, once the countdown runs out, releases the asset groups, resets the banners and either
// selects slot 3 for the ranking entry (when the slot's timing is ready) or closes the side session and restarts.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {

// match_asset_wait_release_all @0C0C2ED8: see above. The state's s32 +32 is the countdown; the restart enters phase 5
// with +24 = 16 when a best goal of the day is set (0C2E486C), otherwise phase 1 with +24 = 120. Ends by putting the
// wait mode back (asset_wait_mode_set, a tail jump).
void asset_wait_release_all(ContextPointer context) {
    constexpr uint32_t kClearLayerFlags = 0x0C0E9070;
    constexpr uint32_t kChosenTeam = 0x0C2DCEB8, kTeamAssetSlots = 0x0C165254, kCardBusy = 0x0C345FA5;
    constexpr uint32_t kUndoRequest = 0x0C2DCEBC, kGoalOfTheDayBest = 0x0C2E486C, kClosed = 0x0C2E46F8;
    constexpr uint32_t kStateCountdown = 32;

    const auto state = [&] { return MatchContext(context).match_state(); };
    const auto active_slot = [&] {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(load<uint32_t>(context.address + 12) + 10)));
    };
    uint32_t waitMode;
    {
        GuestFrame frame(12);   // saved r13 and pr, the wait mode
        waitMode = call::asset_wait_mode_get();
        call::asset_wait_mode_set(static_cast<uint32_t>(-2));
        if (load<uint32_t>(state() + kStateCountdown) == 320) {
            call_game(kClearLayerFlags);
            call::hud_draw_stats_panels(7u);
            call::screen_fade_start(3u, 20u);
        }
        if (load<uint32_t>(state() + kStateCountdown) == 120) call::snd_cue_cmd_12(127u);
        const uint32_t left = load<uint32_t>(state() + kStateCountdown);
        store<uint32_t>(state() + kStateCountdown, left - 1);
        if (static_cast<int32_t>(left) <= 0) {
            call::asset_group_release_all(2u);
            call::asset_group_release_all(10u);
            call::asset_group_release_all(load<uint32_t>(kTeamAssetSlots + 4 * load<uint32_t>(kChosenTeam)));
            call::hud_reset_banners();
            if (static_cast<uint32_t>(call::match_slot_timing_ready(active_slot())) != 0) {
                call::match_select_slot(3u);
                store<uint32_t>(state() + 28, 20);
            } else {
                store<uint8_t>(kCardBusy, 1);
                call::match_close_side_session(active_slot());
                call::match_init_state_block();
                store<uint32_t>(kUndoRequest, 1);
                if (load<int16_t>(kGoalOfTheDayBest) != 0) {
                    call::match_set_phase(5u);
                    store<uint32_t>(state() + 24, 16);
                } else {
                    call::match_set_phase(1u);
                    store<uint32_t>(state() + 24, 120);
                }
                call_game(kClearLayerFlags);
            }
            store<uint32_t>(kClosed, 1);
        }
    }
    call::asset_wait_mode_set.tail(waitMode);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C2ED8, match_asset_wait_release_all, game::match::asset_wait_release_all)
