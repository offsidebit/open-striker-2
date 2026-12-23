// Match phase handlers (called through the match state's phase table).
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/ai/functions.h"
#include "player/events/functions.h"
#include "player/functions.h"
#include "player/team/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

// Voice cue table: 8 bytes per side value, +0 a frame offset, +4 a sound.
constexpr uint32_t kVoiceCues = 0x0C17B6F8;
constexpr uint32_t kVoiceCueSize = 8;
constexpr uint32_t kCueQuiet = 0x0C25B77C;           // u32: nonzero silences the cues

// Match state fields (the controller's +0x34 record).
constexpr uint32_t kStateMode = 0x04;                // s16
constexpr uint32_t kStateTimer = 0x20;               // u32 intro frames left
constexpr uint32_t kStateCounter30 = 0x30;           // u32, counted down when the intro ends in mode 3
constexpr uint32_t kStateWord54 = 0x54;              // u32, nonzero silences the cues
constexpr int16_t kModeWithCues = 3;

uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + 0x34); }

}  // namespace

// match_intro_countdown: one frame of the kick-off intro. In mode 3 it plays the
// voice cues: the first side's sound 2 frames in, sound 130 at the first
// side's cue offset + 10 and the second side's sound 56 frames later. Both
// teams then take their intro step (and their extra step at 95 frames
// left). When the timer runs out the match moves to phase 1; at 15 frames
// left the midpoint hook runs.
void intro_countdown(ContextPointer context) {
    constexpr int32_t kFirstCue = 2, kSecondCueDelay = 56, kCueOffset = 10;
    constexpr uint32_t kSoundCue = 130;
    constexpr uint32_t kTeamStepFrame = 95, kMidpointFrame = 15;
    constexpr uint32_t kTeamTable = 0x4C, kTeamCount = 2;
    // Saved r9..r13, pr and the two side values.
    GuestFrame frame(32);
    const uint32_t firstValue = frame[0], secondValue = frame[4];
    const int32_t current = call::match_read_side_values(firstValue, secondValue);

    const uint32_t state = match_state(context);
    const int32_t elapsed = static_cast<int32_t>(static_cast<uint32_t>(current) - load<uint32_t>(state + kStateTimer));
    const auto cue = [](uint32_t value) { return kVoiceCues + kVoiceCueSize * value; };
    const int32_t cueFrame = load<int32_t>(cue(load<uint32_t>(firstValue))) + kCueOffset;
    if (load<int16_t>(state + kStateMode) == kModeWithCues && load<uint32_t>(state + kStateWord54) == 0 &&
        load<uint32_t>(kCueQuiet) == 0) {
        if (elapsed == kFirstCue) {
            call::snd_play_se_command_3(load<uint32_t>(cue(load<uint32_t>(firstValue)) + 4));
        } else if (elapsed == cueFrame) {
            call::snd_play_se_command_3(kSoundCue);
        } else if (elapsed == cueFrame + kSecondCueDelay) {
            call::snd_play_se_command_3(load<uint32_t>(cue(load<uint32_t>(secondValue)) + 4));
        }
    }

    for (uint32_t team = 0; team < kTeamCount; ++team) {
        call::player_eligible_check(load<uint32_t>(context.address + kTeamTable + 4 * team));
        if (load<uint32_t>(match_state(context) + kStateTimer) == kTeamStepFrame) {
            call::player_card_check(load<uint32_t>(context.address + kTeamTable + 4 * team));
        }
    }

    const uint32_t timer = load<uint32_t>(match_state(context) + kStateTimer);
    store<uint32_t>(match_state(context) + kStateTimer, timer - 1);
    if (timer == 0) {
        if (load<int16_t>(match_state(context) + kStateMode) == kModeWithCues) {
            call::hud_clear_corner_box();
            const uint32_t counter = match_state(context) + kStateCounter30;
            store<uint32_t>(counter, load<uint32_t>(counter) - 1);
        }
        call::match_set_play_phase(1u);
        call::snd_cue_reset_7();
    } else if (load<uint32_t>(match_state(context) + kStateTimer) == kMidpointFrame) {
        call::match_set_all_players_state();
    }
}

// match_kickoff_start_play: kick-off phase. Both teams take their eligibility step;
// when the phase timer runs out every player is reset to its default
// (ai_refresh_from_entry then player_reset_to_default, on the player's linked record
// +0x274), the kick-off cue 87 plays unless both sides have scored and the
// state's +0x12 word is set, the match moves to phase 2, the camera record
// (+0x1C) is reset, both teams take their start step, the HUD is refreshed
// when either team's +0x124 word is clear, and the sound cues are reset
// (a tail call).
void kickoff_start_play(ContextPointer context) {
    constexpr uint32_t kTeamTable = 0x4C, kTeamCount = 2, kPlayerTable = 0xC4;
    constexpr uint32_t kHudWord = 0x0C2E4974;
    constexpr uint32_t kKickoffCuePlayed = 0x0C2E209C;
    constexpr uint32_t kKickoffCue = 87;
    constexpr uint32_t kLinkedRecord = 0xD00, kResetBlock = 0x274, kTeamHudWord = 0x124;
    constexpr uint32_t kStateWord12 = 0x12;
    constexpr uint32_t kPlayersPerTeam = 11;
    const auto team = [&](uint32_t index) { return load<uint32_t>(context.address + kTeamTable + 4 * index); };
    {
        // Saved r8..r13, pr and a local.
        GuestFrame frame(32);
        for (uint32_t i = 0; i < kTeamCount; ++i) call::player_eligible_check(team(i));
        const uint32_t timer = load<uint32_t>(match_state(context) + kStateTimer);
        store<uint32_t>(match_state(context) + kStateTimer, timer - 1);
        if (timer != 0) return;

        for (uint32_t first = 0; first < 2 * kPlayersPerTeam; first += kPlayersPerTeam) {
            for (uint32_t k = 0; k < kPlayersPerTeam; ++k) {
                const uint32_t player = load<uint32_t>(context.address + kPlayerTable + 4 * (first + k));
                const uint32_t linked = load<uint32_t>(player + kLinkedRecord);
                call::ai_refresh_from_entry(linked + kResetBlock, player);
                call::player_reset_to_default(linked + kResetBlock, player);
            }
        }

        const MatchRecord record(context);
        store<uint32_t>(frame[0], record.address());
        if (record.slot(0).counter() + record.slot(1).counter() == 0 ||
            load<int16_t>(match_state(context) + kStateWord12) == 0) {
            call::snd_play_se_command_3(kKickoffCue);
            store<uint32_t>(kKickoffCuePlayed, 1);
        }
        call::match_set_play_phase(2u);
        call::player_set_flags_pair(load<uint32_t>(context.address + 0x1C), 1, 0);
        for (uint32_t i = 0; i < kTeamCount; ++i) call::team_choose_formation(team(i));
        if (load<uint32_t>(team(0) + kTeamHudWord) == 0 || load<uint32_t>(team(1) + kTeamHudWord) == 0) {
            call::hud_panel_start(load<uint32_t>(kHudWord));
        }
    }
    call::snd_cue_reset_7.tail();
}

// attract_title_step: attract title step. At 300 frames left it runs
// screen_fade_reset and clears the camera's +8 word (raising flag 2); below 120
// it sets 0C25B774. Every frame it places sprite frame 3 on layer 0 and,
// while fading in (more than 240 frames left) or out (fewer than 60), draws
// the title sprite 17856 with alpha = frames from the fade end / 60. When
// the timer runs out the scene advances: its index is saved to 0C25B764,
// incremented, and asset_release_scene_handles runs (a tail call).
void attract_title_step(ContextPointer context) {
    constexpr uint32_t kCamera = 0x0C361F3C;
    constexpr uint32_t kCameraFlagDirty = 0x2, kCameraWord8 = 8;
    constexpr uint32_t kTitleLate = 0x0C25B774;        // u32 set below 120 frames
    constexpr uint32_t kSceneSaved = 0x0C25B764;       // u8
    constexpr uint32_t kSceneDone = 0x0C0E9070;        // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kStateFrames = 0x18, kStateScene = 0x06;
    constexpr uint32_t kTitleSprite = 17856;
    constexpr int32_t kSetupFrame = 300, kLateFrame = 120, kFadeInEnd = 240, kFadeOutStart = 60;
    constexpr float kFadeLength = 60.0f, kTitleScaleX = 80.0f;
    constexpr float kTitleDepth = 0x1.003EE8p-9f;      // 0x3B001F74
    const auto frames = [&] { return load<int32_t>(match_state(context) + kStateFrames); };
    {
        // Saved r13, fr14, fr15 and pr.
        GuestFrame frame(16);
        if (frames() == kSetupFrame) {
            call::screen_fade_reset();
            // The original builds the word from zero bytes on both paths of its flag test.
            store<uint32_t>(kCamera + kCameraWord8, 0);
            store<uint32_t>(kCamera, load<uint32_t>(kCamera) | kCameraFlagDirty);
        }
        if (frames() < kLateFrame) store<uint32_t>(kTitleLate, 1);
        call::sprite_layer_alloc(0u, 24u, 14u, 3u);

        int32_t fade = frames() - kFadeInEnd;
        bool drawn = fade > 0;
        if (!drawn) {
            fade = kFadeOutStart - frames();
            drawn = fade > 0;
        }
        if (drawn) {
            const float alpha = static_cast<float>(fade) * 1.0f / kFadeLength;
            call::hud_draw_sprite_alpha(kTitleSprite, 0.0f, 0.0f, kTitleScaleX, kFadeLength, kTitleDepth, alpha);
        }

        const uint32_t state = match_state(context);
        const int32_t left = load<int32_t>(state + kStateFrames) - 1;
        store<int32_t>(state + kStateFrames, left);
        if (left >= 0) return;
        call_game(kSceneDone);
        store<int8_t>(kSceneSaved, static_cast<int8_t>(load<int16_t>(match_state(context) + kStateScene)));
        const uint32_t scene = match_state(context) + kStateScene;
        store<int16_t>(scene, static_cast<int16_t>(load<int16_t>(scene) + 1));
    }
    call::asset_release_scene_handles.tail();
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BED06, match_intro_countdown, game::match::intro_countdown)
VS2_GAME_FUNCTION(0x0C0BF274, match_kickoff_start_play, game::match::kickoff_start_play)
VS2_GAME_FUNCTION(0x0C0A5710, attract_title_step, game::match::attract_title_step)
