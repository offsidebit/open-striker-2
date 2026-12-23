// The attract sequence: scenes run one after the other from the handler
// table at 0C135160, indexed by the s16 at +6 of the match state (the
// controller's +0x34 record; attract_title_step in phases.cpp is entry 2).
//
// Each scene counts down the frame word at +0x18 of the state, saves its
// index to 0C25B764 and steps the index when it is done. A button press on
// either side jumps to scene 7 (0C0A5146); 0C25B764 then tells it which scene
// was interrupted. Scene 5 (0C0A5AD4) runs a demonstration match through
// match_dispatch_state, timed by the u16 frame counter at 0C29E19E. What the
// individual helper calls draw or play is named after names.txt.
#include <cstdint>

#include "abi.h"
#include "camera/functions.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "save/functions.h"
#include "sh4ctx.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

// The match state seen by the attract scenes.
class SceneState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kMode = 0x04;      // s16
    static constexpr uint32_t kScene = 0x06;     // s16: index into the scene table
    static constexpr uint32_t kWord8 = 0x08;     // s16, cleared when the sequence restarts
    static constexpr uint32_t kFrames = 0x18;    // s32: frames left in the scene
    int16_t mode() const { return load<int16_t>(at(kMode)); }
    int16_t scene() const { return load<int16_t>(at(kScene)); }
    int32_t frames() const { return load<int32_t>(at(kFrames)); }
    int16_t word_16() const { return load<int16_t>(at(16)); }
    int16_t word_20() const { return load<int16_t>(at(20)); }
    uint32_t word_76() const { return load<uint32_t>(at(76)); }    // non-zero: the match setup ran
};

SceneState scene_state(ContextPointer context) { return SceneState(load<uint32_t>(context.address + 0x34)); }

constexpr uint32_t kSceneTable = 0x0C135160;      // code addresses, one per scene
constexpr uint32_t kSavedScene = 0x0C25B764;      // u8: scene interrupted / last finished
constexpr uint32_t kTitleLate = 0x0C25B774;       // u32: set by the title scene near its end
constexpr uint32_t kDemoFrame = 0x0C29E19E;       // u16: frame counter of the demonstration match
constexpr uint32_t kDemoClock = 0x0C25B778;       // u32: the demonstration's clock value
constexpr uint32_t kDemoAbort = 0x0C2DCEBC;       // u32: non-zero ends the demonstration early
constexpr uint32_t kResultsBuilt = 0x0C2DCF1C;    // u32: zero until the results tables are built
constexpr uint32_t kResultsPointer = 0x0C2DCF20;  // u32: source of the index tables
constexpr uint32_t kResultsSource = 0x0C2DCF24;

constexpr uint32_t kThunk122cc0 = 0x0C0E9070;     // sprite_layer_clear_flags_all_thunk()
constexpr uint32_t kNoop116c44 = 0x0C116C44;      // scene_fade_hook_noop(a, b, c)

constexpr int32_t kEngineWordQuiet = -2;          // value the engine word holds during a scene change

// The scene index is saved (as a byte) before it is stepped.
void save_and_advance_scene(ContextPointer context) {
    store<int8_t>(kSavedScene, static_cast<int8_t>(scene_state(context).scene()));
    const uint32_t scene = scene_state(context).address() + SceneState::kScene;
    store<int16_t>(scene, static_cast<int16_t>(load<int16_t>(scene) + 1));
}

uint32_t scene_handler(ContextPointer context) {
    return load<uint32_t>(kSceneTable + 4u * static_cast<uint32_t>(scene_state(context).scene()));
}

constexpr uint32_t kCardFlowPending = 0x0C345FA5;  // s8: a memory card load flow is running
constexpr uint32_t kCardFlowPhase = 9;

// While a memory card load flow is pending a scene only steps that flow
// (clearing the flag once it is done). Returns whether it did.
bool step_card_flow() {
    if (load<int8_t>(kCardFlowPending) == 0) return false;
    if (static_cast<uint32_t>(call::vmu_card_sync_step(kCardFlowPhase)) != 0) store<int8_t>(kCardFlowPending, 0);
    return true;
}

// Places sprite slots 2 and 3 at the origin.
void reset_slot_positions() {
    call::gfx_set_slot_position(2, 0, 0);
    call::gfx_set_slot_position(3, 0, 0);
}

// The original halves with the add-carry / arithmetic-shift idiom: a signed
// division by two rounding towards zero.
int32_t half(int32_t value) { return value / 2; }

}  // namespace

// match_attract_step: one frame of the attract sequence. Runs the current scene;
// then, when the scene neither changed its mode nor is the interrupt scene
// (7) or the first (0 or less), a scene has been saved, and either the title
// is near its end or the scene is not 1, 2 or 6, a button press (also not in
// scene 6 of a sequence saved at 5 with exactly 1800 frames left) saves the
// scene, switches to scene 7 for 34 frames and handles the pressed sides.
void attract_step(ContextPointer context) {
    constexpr int16_t kInterruptScene = 7, kScene1 = 1, kScene2 = 2, kScene6 = 6;
    constexpr uint8_t kDemoSaved = 5;
    constexpr int32_t kDemoHoldFrames = 1800, kInterruptFrames = 34;
    {
        GuestFrame frame(8);    // pr and the saved mode
        const int16_t mode = scene_state(context).mode();
        store<uint32_t>(kTitleLate, 0);
        call_game(scene_handler(context));
        if (scene_state(context).mode() != mode) return;
        const int16_t scene = scene_state(context).scene();
        if (scene <= 0) return;
        if (load<uint8_t>(kSavedScene) == 0) return;
        if (scene == kInterruptScene || scene == kScene1) return;
        if (load<uint32_t>(kTitleLate) != 1 && (scene == kScene6 || scene == kScene2)) return;
        call::match_step_dispatch_hook_noop();
        if (load<uint8_t>(kSavedScene) == kDemoSaved && scene_state(context).scene() == kScene6 &&
            scene_state(context).frames() == kDemoHoldFrames) {
            return;
        }
        if (static_cast<uint32_t>(call::match_check_side_buttons()) == 0) return;
        store<int8_t>(kSavedScene, static_cast<int8_t>(scene_state(context).scene()));
        store<int16_t>(scene_state(context).address() + SceneState::kScene, kInterruptScene);
        store<int32_t>(scene_state(context).address() + SceneState::kFrames, kInterruptFrames);
    }
    call::match_substate_continuation.tail();
}

// match_interrupt_scene (scene 7, the interrupt): when the demonstration (scene 5)
// was interrupted, the match state machine runs once more; then the common
// scene end 0C0A4FE4.
void interrupt_scene() {
    constexpr uint8_t kDemoScene = 5;
    if (load<uint8_t>(kSavedScene) == kDemoScene) {
        GuestFrame frame(4);    // pr
        call::match_dispatch_state();
    }
    call::match_attract_interrupt_reset.tail();
}

// match_scene_3_start (scene 3): sets word +0x70 of the context's +8 record to 2, recovers the
// save block, resets the demonstration counter, gives the scene 130 frames,
// steps the scene and plays sound 454 on channel 11 with the engine word
// held at -2; then flushes the view and builds packets (19, 30).
void scene_3_start(ContextPointer context) {
    constexpr uint32_t kRecordWord = 112;
    constexpr uint32_t kRecordValue = 2;
    constexpr int32_t kFrames = 130;
    constexpr uint32_t kSound = 454, kChannel = 11, kChannelMode = 4;
    {
        GuestFrame frame(8);    // pr and the saved engine word
        store<uint32_t>(load<uint32_t>(context.address + 8) + kRecordWord, kRecordValue);
        call::save_recover_block();
        store<uint16_t>(kDemoFrame, 0);
        store<int32_t>(scene_state(context).address() + SceneState::kFrames, kFrames);
        save_and_advance_scene(context);
        const uint32_t engineWord = call::asset_wait_mode_get();
        call::asset_wait_mode_set(kEngineWordQuiet);
        call::snd_channel_load_sound(kSound, kChannel, kChannelMode);
        call::asset_wait_mode_set(engineWord);
        call::gfx_flush_dirty_state();
    }
    call::screen_fade_start.tail(19, 30);
}

// match_scene_4_pass (scene 4): steps the scene, runs a match frame and goes
// straight on to the next scene's handler.
void scene_4_pass(ContextPointer context) {
    {
        GuestFrame frame(4);    // pr
        call_game(kThunk122cc0);
        save_and_advance_scene(context);
        call_game(kNoop116c44, 12288, 768, 0);
        call::match_setup();
    }
    tail_call_game(scene_handler(context));
}

// match_scene_9_start (scene 9): recovers the save block, runs a match frame,
// resets the demonstration counter, builds the results tables the first
// time, then gives the scene 1500 frames and steps it.
void scene_9_start(ContextPointer context) {
    constexpr int32_t kFrames = 1500;
    GuestFrame frame(4);    // pr
    call::save_recover_block();
    call::match_setup();
    store<uint16_t>(kDemoFrame, 0);
    if (load<uint32_t>(kResultsBuilt) == 0) {
        store<uint32_t>(kResultsPointer, kResultsSource);
        call::stats_update_daily_ranking();
        call::compare_orderings(load<uint32_t>(kResultsPointer));
    }
    store<int32_t>(scene_state(context).address() + SceneState::kFrames, kFrames);
    save_and_advance_scene(context);
}

// match_demo_scene (scene 5): one frame of the demonstration match. Around the
// match frame (match_dispatch_state) it runs the voice cues up to frame
// 1130, the score banner during frames 1..2097, starts track 2 at frame 1,
// builds packets (0, 10) at 2090, clears 0C2E46F8 at 2098 and flushes the
// view after 2090. At frame 2100 (or when aborted) the demonstration ends:
// the asset group is released, the match setup undone and state 6 entered.
void demo_scene(ContextPointer context) {
    constexpr uint32_t kPlayTrack = 0x0C116066;        // snd_play_track_global(track)
    constexpr uint32_t kWord2e46f8 = 0x0C2E46F8;
    constexpr uint32_t kStartClock = 31;
    constexpr int32_t kCueEnd = 1130, kBannerEnd = 2098, kPacketsFrame = 2090, kEndFrame = 2100;
    constexpr int32_t kTrackFrame = 1;
    constexpr uint32_t kTrack = 2;
    constexpr uint8_t kDemoScene = 5;
    const auto frame_count = [] { return static_cast<int32_t>(load<uint16_t>(kDemoFrame)); };
    GuestFrame frame(8);    // r13 and pr

    if (frame_count() == 0) store<uint32_t>(kDemoClock, kStartClock);
    if (!(frame_count() > kCueEnd)) call::clock_sprite_cues_update();
    const int32_t banner = frame_count();
    if (banner > 0 && banner < kBannerEnd) call::hud_draw_score_row();
    call::match_dispatch_state();
    if (frame_count() == kTrackFrame) call_game(kPlayTrack, kTrack);
    if (frame_count() == kPacketsFrame) {
        call_game(kThunk122cc0);
        call::screen_fade_start(0, 10);
    }
    if (frame_count() == kBannerEnd) store<uint32_t>(kWord2e46f8, 0);
    if (frame_count() > kPacketsFrame) call::gfx_flush_dirty_state();
    if (load<uint32_t>(kDemoAbort) == 0 && frame_count() < kEndFrame) return;
    call::asset_group_release_all(0);
    if (scene_state(context).word_76() != 0) call::match_undo_setup();
    call::match_enter_attract_scene();
    store<uint8_t>(kSavedScene, kDemoScene);
}

// match_scene_1_step (scene 1): flushes the view while 30..59 and 15..29 frames
// are left, builds packets (272, 30) at 60, (17, 15) at 30 and (18, 15) at
// 15 frames, and counts down. When the count was already zero the scene
// ends: with the engine word held at -2 it clears flags 0x80008 of the
// context's +0x44 word, gives the next scene 300 frames and steps the scene.
void scene_1_step(ContextPointer context) {
    constexpr uint32_t kContextFlags = 68;
    constexpr uint32_t kClearedFlags = 0xFFF7FFF7;
    constexpr int32_t kNextFrames = 300;
    uint32_t engineWord;
    {
        GuestFrame frame(20);    // r13, pr and 12 bytes of locals
        const int32_t first = scene_state(context).frames();
        if (first < 60 && first >= 30) call::gfx_flush_dirty_state();
        const int32_t second = scene_state(context).frames();
        if (second < 30 && second >= 15) call::gfx_flush_dirty_state();
        switch (scene_state(context).frames()) {
            case 60: call::screen_fade_start(272, 30); break;
            case 30:
                call_game(kThunk122cc0);
                call::screen_fade_start(17, 15);
                break;
            case 15: call::screen_fade_start(18, 15); break;
            default: break;
        }
        const uint32_t frames = scene_state(context).address() + SceneState::kFrames;
        const int32_t left = load<int32_t>(frames);
        store<int32_t>(frames, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
        if (left != 0) return;

        engineWord = call::asset_wait_mode_get();
        call::asset_wait_mode_set(kEngineWordQuiet);
        const uint32_t flags = context.address + kContextFlags;
        store<uint32_t>(flags, load<uint32_t>(flags) & kClearedFlags);
        call_game(kThunk122cc0);
        call_game(kNoop116c44, 61440u, 768, 0);
        store<int32_t>(scene_state(context).address() + SceneState::kFrames, kNextFrames);
        save_and_advance_scene(context);
    }
    call::asset_wait_mode_set.tail(engineWord);
}

// match_scene_0_opening (scene 0): the opening. At 120 frames left it plays sound
// 507 on channel 10 (engine word held at -2), resets slots 2 and 3, loads
// asset group 0 and builds packets (16, 1); at 119 it picks a random pair of
// teams for slots 0 and 1; at 118 it runs one match frame and the message
// pair with the sound reset; at 60 it places sprites 18766 and 18767
// centred by their sizes (records at 0C1A626C and 0C1A6272: width at +4,
// height at +5) and builds packets (273, 45). At the end the next scene
// gets 130 frames and the attract counter 0C25B758 is incremented.
void scene_0_opening(ContextPointer context) {
    constexpr uint32_t kNoopFlag = 0x0C116BB0;         // match_scene_step_hook_noop(&flag)
    constexpr uint32_t kSizeA = 0x0C1A6272, kSizeB = 0x0C1A626C;    // u8 width at +4, height at +5
    constexpr uint32_t kSpriteB = 18766, kSpriteA = 18767, kLayer = 4;
    constexpr int32_t kAreaWidth = 80, kAreaHeight = 60, kOffsetB = 4;
    constexpr uint32_t kAttractCount = 0x0C25B758;
    constexpr int32_t kNextFrames = 130;
    GuestFrame frame(24);    // r13, pr and 16 bytes of locals: flag at +0, engine word at +4, pair at +8/+12
    const uint32_t flag = frame[0];
    store<uint32_t>(flag, 0);
    if (step_card_flow()) return;

    call::match_reset_vars(0);
    call_game(kNoopFlag, flag);
    switch (scene_state(context).frames()) {
        case 120: {
            const uint32_t engineWord = call::asset_wait_mode_get();
            call::asset_wait_mode_set(kEngineWordQuiet);
            call::snd_channel_load_sound(507, 10, 32);
            call_game(kThunk122cc0);
            reset_slot_positions();
            call::asset_slot_update(0);
            call::screen_fade_start(16, 1);
            call::asset_wait_mode_set(engineWord);
            break;
        }
        case 119:
            call::rand_pick_team_pair(frame[8], frame[12]);
            call::match_set_slot_value(0, static_cast<int32_t>(load<int8_t>(frame[8])));
            call::match_set_slot_value(1, static_cast<int32_t>(load<int8_t>(frame[12])));
            call::match_update_slot_roles(0);
            call::match_update_slot_roles(1);
            break;
        case 118: {
            const uint32_t engineWord = call::asset_wait_mode_get();
            call::asset_wait_mode_set(kEngineWordQuiet);
            call::snd_cmd_reset_main();
            call::match_setup();
            call::hud_show_player_banner_pair();
            call::match_check_pos_cond();
            call::asset_wait_mode_set(engineWord);
            break;
        }
        case 60: {
            const auto width = [](uint32_t size) { return static_cast<int32_t>(load<uint8_t>(size + 4)); };
            const auto height = [](uint32_t size) { return static_cast<int32_t>(load<uint8_t>(size + 5)); };
            call::sprite_layer_alloc(kLayer, half(kAreaWidth - width(kSizeB)) + kOffsetB,
                      half(kAreaHeight - height(kSizeA)) - height(kSizeB), kSpriteB);
            call::sprite_layer_alloc(kLayer, half(kAreaWidth - width(kSizeA)), half(kAreaHeight - height(kSizeA)),
                      kSpriteA);
            call::screen_fade_start(273, 45);
            break;
        }
        default: break;
    }
    if (load<uint32_t>(flag) == 1) return;
    const uint32_t frames = scene_state(context).address() + SceneState::kFrames;
    const int32_t left = load<int32_t>(frames);
    store<int32_t>(frames, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
    if (left != 0) return;
    store<int32_t>(scene_state(context).address() + SceneState::kFrames, kNextFrames);
    save_and_advance_scene(context);
    store<uint32_t>(kAttractCount, load<uint32_t>(kAttractCount) + 1);
}

// match_scene_6_title (scene 6): the title sequence, 1800 frames counting down.
// Above 1784 frames it runs timed events (at +16: reset and asset group 25,
// at +8: packets (1, 60) after the demonstration or (3, 30), at +3: hides
// panel 4); from 1762 down it flushes the view; below 1784 it draws the
// score banner and marks the title as late. At 30 it builds packets (2, 30)
// and from 30 down fades sprite 17856 in; at 1740 it plays effect 81 and at
// 1440 track 28 (with sound 480 on channel 11). When the time is up the
// match is set up for phase 2 (16 frames), the HUD and sound reset and the
// sound cue 127 issued.
void scene_6_title(ContextPointer context) {
    constexpr int32_t kEventBase = 1784, kFlushFrom = 1762, kSoundFrame = 1740, kTrackFrame = 1440;
    constexpr int32_t kFadeFrames = 30;
    constexpr uint32_t kPlayTrack = 0x0C115FE4;        // snd_play_track(track)
    constexpr uint32_t kTitleSprite = 17856;
    constexpr float kFadeLength = 30.0f, kSpriteWidth = 81.0f, kSpriteHeight = 61.0f;
    constexpr float kSpriteDepth = 0x1.003EE8p-9f;     // 0x3B001F74
    constexpr uint32_t kGroup = 25;
    constexpr uint8_t kDemoScene = 5;
    {
        GuestFrame frame(20);    // r13, r12, fr15, pr and the saved engine word
        if (step_card_flow()) return;
        if (scene_state(context).frames() >= kFlushFrom) call::gfx_flush_dirty_state();
        if (scene_state(context).frames() >= kEventBase) {
            switch (scene_state(context).frames() - kEventBase) {
                case 16: {
                    const uint32_t engineWord = call::asset_wait_mode_get();
                    call::asset_wait_mode_set(kEngineWordQuiet);
                    call::screen_fade_reset();
                    reset_slot_positions();
                    call::asset_slot_update(kGroup);
                    call::asset_wait_mode_set(engineWord);
                    break;
                }
                case 8:
                    if (load<uint8_t>(kSavedScene) == kDemoScene) {
                        call::screen_fade_start(1, 60);
                    } else {
                        call::screen_fade_start(3, 30);
                    }
                    break;
                case 3: call::hud_place_panel_four_cells(); break;
                default: break;
            }
        } else {
            call::hud_draw_score_row();
            store<uint32_t>(kTitleLate, 1);
        }
        if (scene_state(context).frames() == kFadeFrames) call::screen_fade_start(2, 30);
        if (!(scene_state(context).frames() > kFadeFrames)) {
            const int32_t fade = static_cast<int32_t>(static_cast<uint32_t>(kFadeFrames) -
                                                      static_cast<uint32_t>(scene_state(context).frames()));
            const float alpha = static_cast<float>(fade) / kFadeLength;
            call::hud_draw_sprite_alpha(kTitleSprite, -1.0f, -1.0f, kSpriteWidth, kSpriteHeight, kSpriteDepth, alpha);
        }
        if (scene_state(context).frames() == kSoundFrame) call::snd_play_se_command_3(81);
        if (scene_state(context).frames() == kTrackFrame) {
            const uint32_t engineWord = call::asset_wait_mode_get();
            call::asset_wait_mode_set(kEngineWordQuiet);
            call::snd_channel_load_sound(480, 11, 4);
            call_game(kPlayTrack, 28);
            call::asset_wait_mode_set(engineWord);
        }
        const uint32_t frames = scene_state(context).address() + SceneState::kFrames;
        const int32_t left = load<int32_t>(frames);
        store<int32_t>(frames, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
        if (left != 0) return;
        call::screen_fade_reset();
        call_game(kThunk122cc0);
        call_game(kNoop116c44, 12288, 768, 0);
        call::match_set_phase(2);
        store<int32_t>(scene_state(context).address() + SceneState::kFrames, 16);
        call::match_init_both_slot_records();
        call::camera_set_fov(1);
        call::asset_group_release_all(kGroup);
        call::hud_reset_banners();
        call::snd_channel_release(10);
        call::snd_channel_release(9);
    }
    call::snd_cue_cmd_12.tail(127);
}

// match_scene_8_lineup (scene 8): the team line-up. At 16 frames left it places
// slots 2 and 3; at 15 it picks a random pair of teams (rand_pick_team_pair) for
// slots 0 and 1 and loads their assets (group 23 with layer 5's handler
// switched to 2 the first time round, otherwise group 14); at 14, unless the
// local flag is set, it updates the slot pair. Then it counts down and steps
// the scene. The flag is a local that only the empty stub 0C116BB0 gets to
// see, so it stays 0; it is read back from the frame all the same.
void scene_8_lineup(ContextPointer context) {
    constexpr uint32_t kNoopFlag = 0x0C116BB0;         // match_scene_step_hook_noop(&flag)
    constexpr uint32_t kNoopSlots = 0x0C116BE4;        // hud_panel_slots_hook_noop(a, b, c, d, e (on the stack))
    constexpr uint32_t kLayer = 5, kGroupFirst = 23, kGroupAgain = 14;
    GuestFrame frame(16);    // pr and 12 bytes of locals: the flag at +0, the pair at +4 and +8
    const uint32_t flag = frame[0];
    store<uint32_t>(flag, 0);
    call_game(kNoopFlag, flag);
    switch (scene_state(context).frames()) {
        case 16: {
            {
                GuestFrame stackArgument(4);
                store<uint32_t>(stackArgument[0], 1);
                call_game(kNoopSlots, 0, 8, 31, 20);
            }
            call::gfx_set_slot_position(2, 0, 0);
            call::gfx_set_slot_position(3, 0, 0);
            break;
        }
        case 15:
            call::rand_pick_team_pair(frame[4], frame[8]);
            call::match_set_slot_value(0, static_cast<int32_t>(load<int8_t>(frame[4])));
            call::match_set_slot_value(1, static_cast<int32_t>(load<int8_t>(frame[8])));
            if (load<uint32_t>(kResultsBuilt) == 0) {
                call::sprite_layer_set_handler(kLayer, 2);
                call::asset_slot_update(kGroupFirst);
                call::sprite_layer_set_handler(kLayer, 0);
            } else {
                call::asset_slot_update(kGroupAgain);
            }
            break;
        case 14:
            if (load<uint32_t>(flag) == 0) call::match_update_slot_roles(0);
            break;
        default: break;
    }
    if (load<uint32_t>(flag) == 1) return;
    const uint32_t frames = scene_state(context).address() + SceneState::kFrames;
    const int32_t left = load<int32_t>(frames);
    store<int32_t>(frames, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
    if (left != 0) return;
    call_game(kThunk122cc0);
    save_and_advance_scene(context);
}

// match_scene_10_results (scene 10): the results timeline, 1500 frames. On the
// second pass (0C2DCF1C set) it schedules events at frames 1260 (reset and
// packets 18/128), 1212 (word 0C2E1F88 = 30000 when the context's +0x24
// record has 2 at +2), 1196 (word = 30000) and 660 (word = 0, packets
// 20/64). Every frame it draws the score banner (while the demonstration
// counter is non-zero), runs the match state and the results display of the
// elapsed time (hud_table_script_step on the second pass, hud_draw_results_page on the first).
// When the time is up or the scene is aborted, it releases asset groups 14
// and 23 and, unless 0C2E46F8 was set (which it then clears), resets the
// match, picks the next phase (5 after a goal-of-the-day best, 1 for 120
// frames; 6 when the byte at 0C29DD1C is clear) and toggles that byte and
// the pass flag.
void scene_10_results(ContextPointer context) {
    constexpr uint32_t kEventWord = 0x0C2E1F84 + 4;
    constexpr uint32_t kWord2e46f8 = 0x0C2E46F8;
    constexpr uint32_t kAlternate = 0x0C29DD1C;        // s8, toggled together with the pass flag
    constexpr uint32_t kGoalOfTheDayBest = 0x0C2E486C; // s16
    constexpr int32_t kLength = 1500;
    constexpr int32_t kEventReset = 1260, kEventFlagged = 1212, kEventSet = 1196, kEventClear = 660;
    constexpr uint32_t kEventValue = 30000;
    constexpr uint8_t kFlaggedCode = 2;
    GuestFrame frame(24);    // r9..r13 and pr

    if (load<uint32_t>(kResultsBuilt) != 0) {
        switch (scene_state(context).frames()) {
            case kEventReset:
                call::screen_fade_reset();
                call::screen_fade_start(18, 128);
                break;
            case kEventFlagged:
                if (load<uint8_t>(load<uint32_t>(context.address + 36) + 2) == kFlaggedCode) {
                    store<uint32_t>(kEventWord, kEventValue);
                }
                break;
            case kEventSet: store<uint32_t>(kEventWord, kEventValue); break;
            case kEventClear:
                store<uint32_t>(kEventWord, 0);
                call::screen_fade_start(20, 64);
                break;
            default: break;
        }
    }
    if (load<uint16_t>(kDemoFrame) > 0) call::hud_draw_score_row();
    call::match_dispatch_state();
    const auto elapsed = [&] {
        const uint32_t frames = static_cast<uint32_t>(scene_state(context).frames());
        return static_cast<int32_t>(static_cast<uint32_t>(kLength) - frames);
    };
    if (load<uint32_t>(kResultsBuilt) != 0) {
        call::hud_table_script_step(elapsed());
    } else {
        call::hud_draw_results_page(load<uint32_t>(kResultsPointer), elapsed());
    }

    const uint32_t frames = scene_state(context).address() + SceneState::kFrames;
    const int32_t left = load<int32_t>(frames);
    store<int32_t>(frames, static_cast<int32_t>(static_cast<uint32_t>(left) - 1));
    if (left >= 1 && load<uint32_t>(kDemoAbort) == 0) return;

    call::asset_group_release_all(14);
    call::asset_group_release_all(23);
    if (load<uint32_t>(kWord2e46f8) != 0) {
        store<uint32_t>(kWord2e46f8, 0);
        return;
    }
    call::screen_fade_reset();
    if (scene_state(context).word_76() != 0) call::match_undo_setup();
    if (load<uint32_t>(kResultsPointer) != 0) store<uint32_t>(kResultsPointer, 0);
    call::match_init_both_slot_records();
    int32_t nextFrames;
    if (load<int8_t>(kAlternate) != 0) {
        if (load<int16_t>(kGoalOfTheDayBest) > 0) {
            call::match_set_phase(5);
            nextFrames = 16;
        } else {
            call::match_set_phase(1);
            nextFrames = 120;
        }
    } else {
        call::match_set_phase(6);
        nextFrames = 16;
    }
    store<int32_t>(scene_state(context).address() + SceneState::kFrames, nextFrames);
    store<uint32_t>(kResultsBuilt, load<uint32_t>(kResultsBuilt) ^ 1);
    store<int8_t>(kAlternate, static_cast<int8_t>(load<int8_t>(kAlternate) ^ 1));
}

// match_scene_21_run_state (scene 21 of the handler table): runs the match state machine once, then the common scene
// end 0C0A4FE4 (a tail call), like the interrupt scene does after an interrupted demonstration.
void run_state_then_end_scene() {
    {
        GuestFrame frame(4);    // pr
        call::match_dispatch_state();
    }
    call::match_attract_interrupt_reset.tail();
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A4F1C, match_attract_step, game::match::attract_step)
VS2_GAME_FUNCTION(0x0C0A5146, match_interrupt_scene, game::match::interrupt_scene)
VS2_GAME_FUNCTION(0x0C0A581C, match_scene_3_start, game::match::scene_3_start)
VS2_GAME_FUNCTION(0x0C0A587C, match_scene_4_pass, game::match::scene_4_pass)
VS2_GAME_FUNCTION(0x0C0A6094, match_scene_9_start, game::match::scene_9_start)
VS2_GAME_FUNCTION(0x0C0A5AD4, match_demo_scene, game::match::demo_scene)
VS2_GAME_FUNCTION(0x0C0A55FE, match_scene_1_step, game::match::scene_1_step)
VS2_GAME_FUNCTION(0x0C0A5F90, match_scene_8_lineup, game::match::scene_8_lineup)
VS2_GAME_FUNCTION(0x0C0A60DE, match_scene_10_results, game::match::scene_10_results)
VS2_GAME_FUNCTION(0x0C0A5412, match_scene_0_opening, game::match::scene_0_opening)
VS2_GAME_FUNCTION(0x0C0A5B8E, match_scene_6_title, game::match::scene_6_title)
VS2_GAME_FUNCTION(0x0C0A6612, match_scene_21_run_state, game::match::run_state_then_end_scene)
