// The closing step after a challenge's result: with the asset wait mode at -2 it shows the stats panels at countdown
// 320, sends cue 12 at 120 and, once the countdown runs out, releases the asset groups, resets the banners and either
// selects slot 3 for the ranking entry (when the slot's timing is ready) or closes the side session and restarts.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {

// match_asset_wait_release_all @0C0C2ED8: see above. The state's s32 +32 is the countdown; the restart enters phase 5
// with +24 = 16 when a best goal of the day is set (0C2E486C), otherwise phase 1 with +24 = 120. Ends by putting the
// wait mode back (asset_wait_mode_set, a tail jump).
void asset_wait_release_all(ContextPointer context) {
    constexpr uint32_t kWaitModeGet = 0x0C1230DA, kWaitModeSet = 0x0C1230E0;
    constexpr uint32_t kClearLayerFlags = 0x0C0E9070, kDrawStatsPanels = 0x0C0EB57E, kScreenFadeStart = 0x0C08F6A6;
    constexpr uint32_t kSoundCue12 = 0x0C115F88, kReleaseAssetGroup = 0x0C0EC45C, kResetBanners = 0x0C09A9AA;
    constexpr uint32_t kSlotTimingReady = 0x0C0AB478, kSelectSlot = 0x0C09A972, kCloseSideSession = 0x0C0ABFB4;
    constexpr uint32_t kInitStateBlock = 0x0C0ABC8A, kSetPhase = 0x0C0A4A48;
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
        waitMode = call_game<uint32_t>(kWaitModeGet);
        call_game(kWaitModeSet, static_cast<uint32_t>(-2));
        if (load<uint32_t>(state() + kStateCountdown) == 320) {
            call_game(kClearLayerFlags);
            call_game(kDrawStatsPanels, 7u);
            call_game(kScreenFadeStart, 3u, 20u);
        }
        if (load<uint32_t>(state() + kStateCountdown) == 120) call_game(kSoundCue12, 127u);
        const uint32_t left = load<uint32_t>(state() + kStateCountdown);
        store<uint32_t>(state() + kStateCountdown, left - 1);
        if (static_cast<int32_t>(left) <= 0) {
            call_game(kReleaseAssetGroup, 2u);
            call_game(kReleaseAssetGroup, 10u);
            call_game(kReleaseAssetGroup, load<uint32_t>(kTeamAssetSlots + 4 * load<uint32_t>(kChosenTeam)));
            call_game(kResetBanners);
            if (call_game<uint32_t>(kSlotTimingReady, active_slot()) != 0) {
                call_game(kSelectSlot, 3u);
                store<uint32_t>(state() + 28, 20);
            } else {
                store<uint8_t>(kCardBusy, 1);
                call_game(kCloseSideSession, active_slot());
                call_game(kInitStateBlock);
                store<uint32_t>(kUndoRequest, 1);
                if (load<int16_t>(kGoalOfTheDayBest) != 0) {
                    call_game(kSetPhase, 5u);
                    store<uint32_t>(state() + 24, 16);
                } else {
                    call_game(kSetPhase, 1u);
                    store<uint32_t>(state() + 24, 120);
                }
                call_game(kClearLayerFlags);
            }
            store<uint32_t>(kClosed, 1);
        }
    }
    tail_call_game(kWaitModeSet, waitMode);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C2ED8, match_asset_wait_release_all, game::match::asset_wait_release_all)
