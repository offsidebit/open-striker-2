// The line-up scene before a match: its frame step, the opening that scatters the players of the active team over
// random points behind the line (no two closer than 1 unit) and turns them towards the camera, the loading of its
// track and panels, the countdowns of its sub-steps, the closing that hands over to the slot counters and banners,
// and the state reset that waits for the memory card.
//
// The scene's row of slot words is the word at 0C2E4C00 (0C2E4B78 once filled); the s32 at +28 of the match state
// counts each sub-step's frames down and the s16 at +14 of the state is the sub-step.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "math/fsca.h"
#include "player/ai/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/zones/functions.h"
#include "save/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSceneRow = 0x0C2E4C00;      // word: the scene's slot row, 0 before the first opening
constexpr uint32_t kFilledRow = 0x0C2E4B78;
constexpr uint32_t kStateCountdown = 28;        // s32 of the match state
constexpr uint32_t kStateSubStep = 14;          // s16 of the match state

uint32_t state_of(ContextPointer context) { return MatchContext(context).match_state(); }

// The record's slot byte (+10 of the match record), sign-extended as `mov.b` loads it.
int32_t record_slot(ContextPointer context) { return load<int8_t>(load<uint32_t>(context.address + 12) + 10); }

void count_up_sub_step(ContextPointer context) {
    const uint32_t state = state_of(context);
    store<int16_t>(state + kStateSubStep, static_cast<int16_t>(load<int16_t>(state + kStateSubStep) + 1));
}

// One player of the line-up: random points (x = -3 or 3 by side, y in -31..-3) are drawn at the end of the point
// table until none of the points before it is closer than 1, then the player is posed there turned by a random
// heading, and the point count goes up.
void place_player(uint32_t player, uint32_t index) {
    constexpr uint32_t kPointCount = 0x0C2DCF18, kPoints = 0x0C2DCEC0;   // count, then (x, y) float pairs
    constexpr uint32_t kOffsets = 0x0C134628, kAnimations = 0x0C134618;  // by the random pick 0..3
    constexpr float kTooClose = 0x1.ad7f28p-24f;   // 9.9999994e-08 (0x33D6BF94)
    constexpr float kLeanBack = -0x1.1eb85p-4f;    // -0.07 (0xBD8F5C28)
    constexpr float kLeanForward = 0x1.eb851ep-5f; // 0.06 (0x3D75C28F)
    constexpr uint32_t kHalfTeam = 11;
    constexpr uint32_t kKeptFlags = 0xFFFFF55A, kSetFlags = 0x2150;   // -2726, 8528

    const uint32_t pick = op_ftrc(call::rand_float_abs() * 4.0f);
    const uint32_t spread = op_ftrc(call::rand_float_abs() * 32.0f);
    const bool leftHalf = static_cast<int32_t>(index) < static_cast<int32_t>(kHalfTeam);
    uint16_t heading = static_cast<uint16_t>((spread << 8) + 28672);
    heading = static_cast<uint16_t>(static_cast<int16_t>(heading) + (leftHalf ? -16384 : 16384));

    for (;;) {
        bool tooClose = false;
        const uint32_t depthAt = kPoints + 8 * load<uint32_t>(kPointCount) + 4;
        float depth;
        {
            PushedWords pushed{depthAt};
            depth = call::rand_float_abs();
        }
        store<float>(depthAt, -((depth * 28.0f + 3.0f) * 1.0f));
        store<float>(kPoints + 8 * load<uint32_t>(kPointCount), leftHalf ? -3.0f : 3.0f);
        for (uint32_t other = 0; static_cast<int32_t>(other) < static_cast<int32_t>(load<uint32_t>(kPointCount));
             ++other) {
            loop_back_edge(0x0C0984A0);
            const uint32_t point = kPoints + 8 * load<uint32_t>(kPointCount), earlier = kPoints + 8 * other;
            const float dy = load<float>(point + 4) - load<float>(earlier + 4);
            const float dx = load<float>(point) - load<float>(earlier);
            const float squared = dx * dx + dy * dy;
            const float distance = kTooClose > squared ? 0.0f : std::sqrt(squared);
            if (1.0f > distance) {
                tooClose = true;
                break;
            }
        }
        if (!tooClose) break;
        loop_back_edge(0x0C098406);
    }

    call::player_pose_record_init(player);
    const math::SineCosine turn = math::fsca_sin_cos(heading);
    store<uint32_t>(player + 44, heading);
    const int8_t stance = load<int8_t>(player + 17);
    float lean = 0.0f;
    if (pick != 0 && stance != 1) lean = stance == 2 ? kLeanBack : kLeanForward;
    store<float>(player + 1140, lean);

    const uint32_t offset = kOffsets + 8 * pick, point = kPoints + 8 * load<uint32_t>(kPointCount);
    store<float>(player + 1136, load<float>(point) - load<float>(offset) * turn.cos - load<float>(offset + 4) * turn.sin);
    store<float>(player + 1144,
                 turn.sin * load<float>(offset) + load<float>(point + 4) - load<float>(offset + 4) * turn.cos);
    store<uint32_t>(player + 24, (load<uint32_t>(player + 24) & kKeptFlags) | kSetFlags);
    store<uint8_t>(player + 20, 1);
    store<uint8_t>(player + 19, 1);
    call::player_anim_set(player, load<uint32_t>(kAnimations + 4 * pick), load<uint32_t>(player + 24), 1.0f, 1.0f);
    store<uint32_t>(player, 1);
    call::player_anim_frame(player);
    store<uint32_t>(kPointCount, load<uint32_t>(kPointCount) + 1);
}

}  // namespace

// match_scene_player_step_frame @0C098220: runs the handler the table at 0C134604 holds for the state's sub-step;
// once the scene's slot row exists, player_step_frame on the controller's +28 and hud_draw_main (a tail jump).
void scene_player_step_frame(ContextPointer context) {
    constexpr uint32_t kSubStepHandlers = 0x0C134604;
    {
        GuestFrame frame(4);   // saved pr
        const int32_t subStep = load<int16_t>(state_of(context) + kStateSubStep);
        call_game(load<uint32_t>(kSubStepHandlers + 4 * static_cast<uint32_t>(subStep)));
        if (load<uint32_t>(kSceneRow) == 0) return;
        call::player_step_frame(load<uint32_t>(context.address + 28));
    }
    call::hud_draw_main.tail();
}

// match_scene_byte_read_return @0C09824A: the line-up rank of the active slot: its byte +16 (unsigned) v gives 1
// when v <= 10, otherwise (v - 10) / 4 + 1 clamped to 3..11.
int32_t scene_slot_rank(ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + 12);
    const int32_t slot = load<int8_t>(record + 10);
    const int32_t value = load<uint8_t>(record + 36 + 36 * static_cast<uint32_t>(slot) + 16);
    if (value <= 10) return 1;
    int32_t rank = value - 10;
    if (rank < 0) rank += 3;
    rank = (rank >> 2) + 1;
    if (rank < 3) return 3;
    if (rank > 11) return 11;
    return rank;
}

// match_scene_begin_events @0C098298: fills the scene's slot row on the first call; then by the state's countdown:
// 20 resets the screen fade and starts fade 2, 18 starts fade 3, and 19 opens the line-up - clears the sprite
// layers, resets the gauge layers, loads asset slot 11, sets the controller's byte, empties the slots of sides
// whose byte is -2, shows the player banners, resets the controller's player, begins an event track at a random
// point, places every player of the active team whose rank allows it (others are moved away to y = -100) and loads
// the team's asset slot. Every frame counts the countdown down; when it was 0 the sub-step goes up and the slot
// counter rows are drawn.
void scene_begin_events(ContextPointer context) {
    constexpr uint32_t kClearLayerFlags = 0x0C0E9070;
    constexpr uint32_t kEventWord = 0x0C29E120, kPointCount = 0x0C2DCF18;
    constexpr uint32_t kChosenTeam = 0x0C2DCEB8, kTeamAssetSlots = 0x0C165254;
    constexpr float kTrackHeight = 0x1.d3458cp-4f;   // 0.11408 (0x3DE9A2C6)
    constexpr uint32_t kPlayers = 22, kFirstPlayer = 196;
    constexpr int8_t kEmptySide = -2;

    GuestFrame frame(76);   // saved r8..r13, fr12..fr15 and pr, 32 bytes of locals
    if (load<uint32_t>(kSceneRow) == 0) {
        store<uint32_t>(kSceneRow, kFilledRow);
        call::match_slot_table_fill(kFilledRow, static_cast<uint32_t>(record_slot(context)));
    }
    const uint32_t countdown = load<uint32_t>(state_of(context) + kStateCountdown);
    if (countdown == 20) {
        call::screen_fade_reset();
        call::screen_fade_start(2u, 1u);
    } else if (countdown == 19) {
        call_game(kClearLayerFlags);
        call::hud_reset_gauge_layers();
        call::asset_slot_update(11u);
        call::util_store_byte_if_changed(load<uint32_t>(context.address + 32), 2u);
        if (load<int8_t>(load<uint32_t>(context.address + 12) + 44) == kEmptySide) call::match_set_slot_value(0u, 0u);
        if (load<int8_t>(load<uint32_t>(context.address + 12) + 80) == kEmptySide) call::match_set_slot_value(1u, 0u);
        call::hud_show_player_banner_pair();
        call::player_reset_motion_turn_small(load<uint32_t>(context.address + 28));
        store<uint32_t>(kEventWord, 256);
        const float z = call::rand_float_abs() * 4.0f + -2.0f;
        float x;
        {
            PushedWords pushed{float_bits(z)};
            x = call::rand_float_abs() * 4.0f + -2.0f;
        }
        call::match_begin_event_track(load<uint32_t>(context.address + 4), x, kTrackHeight, z);
        store<uint32_t>(kPointCount, 0);
        for (uint32_t index = 0; static_cast<int32_t>(index) < static_cast<int32_t>(kPlayers); ++index) {
            loop_back_edge(0x0C0983A0);   // the loop is entered at its test, which branches back here
            const uint32_t player = load<uint32_t>(context.address + kFirstPlayer + 4 * index);
            bool placed = false;
            if (load<int8_t>(player + 14) == load<int8_t>(load<uint32_t>(context.address + 12) + 10)) {
                const int32_t level = load<int8_t>(player + 13);
                int32_t rank;
                {
                    PushedWords pushed{static_cast<uint32_t>(level)};
                    rank = call::match_scene_byte_read_return();
                }
                if (level >= 11 - rank) {
                    place_player(player, index);
                    placed = true;
                }
            }
            if (!placed) {
                store<float>(player + 1144, -100.0f);
                call::player_anim_frame(player);
            }
        }
        const uint32_t team = load<uint8_t>(load<uint32_t>(context.address + 36) + 2);
        store<uint32_t>(kChosenTeam, team);
        call::asset_slot_update(load<uint32_t>(kTeamAssetSlots + 4 * team));
    } else if (countdown == 18) {
        call::screen_fade_start(3u, 1u);
    }
    const uint32_t state = state_of(context);
    const uint32_t left = load<uint32_t>(state + kStateCountdown);
    store<uint32_t>(state + kStateCountdown, left - 1);
    if (left == 0) {
        count_up_sub_step(context);
        call::hud_draw_slot_counter_rows(load<uint32_t>(kSceneRow));
    }
}

// match_scene_load_track_panels @0C0986E4: with the asset wait mode at -2, loads sound 463 on channel 11 (mode 4) and
// plays track 11; then puts the wait mode back, slots 2 and 3 at (0, 0), starts fade 18 over 32 frames, places the
// scaled panels, sets the countdown to 16 and counts the sub-step up.
void scene_load_track_panels(ContextPointer context) {
    constexpr uint32_t kChannel = 11, kSound = 463;
    {
        GuestFrame frame(8);   // saved pr and the wait mode
        const uint32_t waitMode = call::asset_wait_mode_get();
        call::asset_wait_mode_set(static_cast<uint32_t>(-2));
        call::snd_channel_load_sound(kSound, kChannel, 4u);
        call::snd_play_track(kChannel);
        call::asset_wait_mode_set(waitMode);
        call::gfx_set_slot_position(2u, 0u, 0u);
        call::gfx_set_slot_position(3u, 0u, 0u);
        call::screen_fade_start(18u, 32u);
        call::hud_place_scaled_panels();
    }
    store<uint32_t>(state_of(context) + kStateCountdown, 16);
    count_up_sub_step(context);
}

// match_scene_compare_word_1f88 @0C098744: counts the countdown down; when it was 0, sets the word at 0C2E1F88 to
// 30000, the countdown to 1866 and counts the sub-step up.
void scene_wait_countdown(ContextPointer context) {
    constexpr uint32_t kClockWord = 0x0C2E1F88;
    const uint32_t state = state_of(context);
    const uint32_t left = load<uint32_t>(state + kStateCountdown);
    store<uint32_t>(state + kStateCountdown, left - 1);
    if (left != 0) return;
    store<uint32_t>(kClockWord, 30000);
    store<uint32_t>(state_of(context) + kStateCountdown, 1866);
    count_up_sub_step(context);
}

// match_scene_close_banners @0C098768: counts the countdown down; from 65 up runs match_slot_draw_step on the row and
// the active slot (a hit holds the countdown at 65) and draws the time counter for countdown - 55 (a tail jump); at
// 64 goes on with match_slot_copy_dispatch (a tail jump); at 0 closes the slot's side session, clears 0C2E1F88,
// counts the sub-step up, sets the bytes 0C345FA6 and 0C349F2C, resets the banners and sets the countdown to 30.
void scene_close_banners(ContextPointer context) {
    constexpr uint32_t kClockWord = 0x0C2E1F88, kSessionFlag = 0x0C345FA6, kBannerFlag = 0x0C349F2C;
    constexpr int32_t kDrawFrom = 65;
    const int32_t slot = record_slot(context);
    {
        const uint32_t state = state_of(context);
        store<uint32_t>(state + kStateCountdown, load<uint32_t>(state + kStateCountdown) - 1);
    }
    const uint32_t row = load<uint32_t>(kSceneRow);
    if (static_cast<int32_t>(load<uint32_t>(state_of(context) + kStateCountdown)) >= kDrawFrom) {
        uint32_t hit;
        {
            GuestFrame frame(8);   // saved r13 and pr
            hit = call::match_slot_draw_step(row, static_cast<uint32_t>(slot));
        }
        if (hit != 0) store<uint32_t>(state_of(context) + kStateCountdown, kDrawFrom);
        call::hud_draw_time_counter.tail(load<uint32_t>(state_of(context) + kStateCountdown) - 55);
        return;
    }
    if (load<uint32_t>(state_of(context) + kStateCountdown) == 64) {
        call::match_slot_copy_dispatch.tail(row, static_cast<uint32_t>(slot));
        return;
    }
    if (load<uint32_t>(state_of(context) + kStateCountdown) != 0) return;
    GuestFrame frame(8);   // saved r13 and pr
    call::match_close_side_session(static_cast<uint32_t>(slot));
    store<uint32_t>(kClockWord, 0);
    count_up_sub_step(context);
    store<uint8_t>(kSessionFlag, 1);
    store<uint8_t>(kBannerFlag, 1);
    call::hud_reset_banners();
    store<uint32_t>(state_of(context) + kStateCountdown, 30);
}

// match_scene_init_state_sync @0C098834: counts a positive countdown down; at 0, while the byte 0C345FA6 is set,
// steps the memory card sync (mode 3) and clears the byte once it is done; otherwise initialises the state block,
// sets 0C2DCEBC and 0C2DCF1C to 1, clears the scene's row, sets the byte 0C29DD1C, enters phase 2 and sets the
// state's +24 to 16.
void scene_init_state_sync(ContextPointer context) {
    constexpr uint32_t kSessionFlag = 0x0C345FA6, kUndoRequest = 0x0C2DCEBC, kSceneDone = 0x0C2DCF1C;
    constexpr uint32_t kSceneByte = 0x0C29DD1C;
    {
        const uint32_t state = state_of(context);
        const uint32_t left = load<uint32_t>(state + kStateCountdown);
        if (static_cast<int32_t>(left) > 0) store<uint32_t>(state + kStateCountdown, left - 1);
    }
    if (load<uint32_t>(state_of(context) + kStateCountdown) != 0) return;
    GuestFrame frame(4);   // saved pr
    if (load<int8_t>(kSessionFlag) != 0) {
        if (static_cast<uint32_t>(call::vmu_card_sync_step(3u)) == 0) return;
        store<uint8_t>(kSessionFlag, 0);
        return;
    }
    call::match_init_state_block();
    store<uint32_t>(kUndoRequest, 1);
    store<uint32_t>(kSceneRow, 0);
    store<uint32_t>(kSceneDone, 1);
    store<uint8_t>(kSceneByte, 1);
    call::match_set_phase(2u);
    store<uint32_t>(state_of(context) + 24, 16);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C098220, match_scene_player_step_frame, game::match::scene_player_step_frame)
VS2_GAME_FUNCTION(0x0C09824A, match_scene_byte_read_return, game::match::scene_slot_rank)
VS2_GAME_FUNCTION(0x0C098298, match_scene_begin_events, game::match::scene_begin_events)
VS2_GAME_FUNCTION(0x0C0986E4, match_scene_load_track_panels, game::match::scene_load_track_panels)
VS2_GAME_FUNCTION(0x0C098744, match_scene_compare_word_1f88, game::match::scene_wait_countdown)
VS2_GAME_FUNCTION(0x0C098768, match_scene_close_banners, game::match::scene_close_banners)
VS2_GAME_FUNCTION(0x0C098834, match_scene_init_state_sync, game::match::scene_init_state_sync)
