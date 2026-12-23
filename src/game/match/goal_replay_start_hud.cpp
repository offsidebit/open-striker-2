// match_goal_replay_start_hud: the step after a goal (and of the other replay modes): clears the state bytes and three
// sprite layers, redraws the HUD panels and resets the goal net, starts the goal replay playback for the replay
// modes, and in mode 1 (the celebration) scatters the 22 players in two loose groups by level rank with a random
// pose; then advances the match state's step (+20, by 1 in mode 1, else by 3) and runs that step's handler.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "sh4ctx.h"

namespace vs2::game::match {

void goal_replay_start_hud(ContextPointer context) {
    constexpr uint32_t kStepHandlers = 0x0C13A0F8;       // handler per step (+20)
    constexpr uint32_t kPanelValue = 0x0C2E4974, kReplayKind = 0x0C29E16A, kGoalOfTheDayBest = 0x0C2E486C;
    constexpr uint32_t kCtxWorld = 4, kCtxCamera = 28, kCtxState = 52, kCtxObjects = 196;
    constexpr uint32_t kPlayerFlags = 24, kPlayerHeading = 44, kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144;
    constexpr uint32_t kClearedFlags = ~0xA5u;   // -166
    constexpr uint32_t kSetFlags = 336;
    constexpr int32_t kTeamSize = 11, kPlayers = 22, kCelebration = 549;

    const SavedMacl savedMacl;
    const SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(228);   // r8..r13, fr12..fr15, pr, macl and 180 bytes of locals
    const auto mode = [&]() { return load<int16_t>(load<uint32_t>(context.address + kCtxState) + 4); };
    call::match_set_state_bytes(0, 0, 0, 0);
    call::sprite_layer_clear_flag0_all(0);
    call::sprite_layer_clear_flag0_all(1);
    call::sprite_layer_clear_flag0_all(5);
    if (mode() == 3) call::hud_update_panel(load<uint32_t>(kPanelValue));
    call::hud_place_scaled_panels();
    call::goal_net_reset();
    {
        const int16_t current = mode();
        if (current != 3 && current != 5 && current != 6 && current != 8) call::hud_table_draw_corners(2);
    }
    if (mode() == 6) {
        call::replay_start_goal_playback(1, 11, 0);
    } else if (mode() == 8) {
        call::replay_start_goal_playback(1, static_cast<int32_t>(load<int8_t>(kReplayKind)), 0);
    } else if (load<int16_t>(kGoalOfTheDayBest) != 0 && mode() != 1) {
        call::replay_start_goal_playback(1, 6, 0);
    }
    call::player_init_goal_replay_slot(load<uint32_t>(context.address + kCtxCamera));
    call::match_set_all_players_state();
    int32_t steps = 3;
    if (mode() == 1) {
        call::match_set_state_bytes(1, 0, 0, 0);
        // Two 44-byte rank tables (player numbers) at +92, and the scores at +4.
        const uint32_t ranks = frame[92];
        call::team_rank_players_by_level(ranks, frame[4]);
        for (int32_t index = 0;;) {
            const int32_t team = game_div(index, kTeamSize);
            const uint32_t row = ranks + multiply_32(static_cast<uint32_t>(team), 44);
            const int32_t place = game_mod(index, kTeamSize);
            store<int32_t>(frame[0], place);
            const uint32_t number = load<uint32_t>(row + 4 * static_cast<uint32_t>(place));
            const uint32_t player = load<uint32_t>(context.address + kCtxObjects + 4 * number);
            const float teamFloat = static_cast<float>(team);
            store<uint32_t>(player + kPlayerHeading, 0);
            store<float>(player + kPlayerY, 0.0f);
            float spread;
            {
                PushedWords pushed{float_bits(teamFloat)};
                spread = call::rand_float_abs() * 0x1.333332p-2f;
            }
            float x = 0x1.999998p+0f * teamFloat + spread;
            x += -0x1.e66664p-1f;
            store<float>(player + kPlayerX, x);
            const float depth = static_cast<float>(load<int32_t>(frame[0])) * 0x1.199998p+0f;
            store<float>(player + kPlayerZ, -((-0x1.63333p+3f - depth) * 1.0f));
            store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & kClearedFlags);
            store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kSetFlags);
            const float random = call::rand_float_abs() * 20.0f;
            const float startFrame = static_cast<float>(static_cast<int32_t>(op_ftrc(random)));
            call::player_anim_set(player, kCelebration, load<uint32_t>(player + kPlayerFlags), startFrame, 1.0f);
            ++index;
            store<uint32_t>(player, 1);
            if (index >= kPlayers) break;
            loop_back_edge(0x0C0C1A4E);
        }
        call::match_begin_event_track(load<uint32_t>(context.address + kCtxWorld), 0.0f, 0x1.d3458cp-4f, 0.0f);
        steps = 1;
    }
    const uint32_t step = load<uint32_t>(context.address + kCtxState) + 20;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + steps));
    const int32_t index = load<int16_t>(load<uint32_t>(context.address + kCtxState) + 20);
    call_game(load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(index)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C192C, match_goal_replay_start_hud, game::match::goal_replay_start_hud)
