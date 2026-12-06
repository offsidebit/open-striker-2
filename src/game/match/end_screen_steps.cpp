// The steps of the match end screens: the table at 0C13A1DC holds one handler per step (the s16 at match state +20),
// each of which counts the state's timer (+32) down, does its work on given timer values, and moves to a later step
// when the timer runs out. They show the team statistics panels, replay the goals of the match one by one, and close
// the side sessions at the end.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/sprite_layout.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

// Context fields.
constexpr uint32_t kCtxOptions = 12;     // options block: +10 active side (s8), +11 match kind, 36-byte side records at +36
constexpr uint32_t kCtxSlotBlock = 28;   // block with the display mode byte +208
constexpr uint32_t kCtxModeRecord = 32;  // mode record (+0 code byte, +10 slot byte)
constexpr uint32_t kCtxDisplay = 36;     // display record (hud_display_*)
constexpr uint32_t kCtxState = 52;       // match state: +8 s16 flag, +20 s16 step, +28 word, +32 timer
constexpr uint32_t kCtxPlayers = 196;    // 22 player record pointers
constexpr uint32_t kPlayerBytes = 88;

constexpr uint32_t kOptionsSide = 10, kOptionsKind = 11, kSideRecords = 36, kSideRecordBytes = 36;
constexpr uint32_t kSideKind = 8;        // side record: s8 kind (37: no team)
constexpr uint32_t kStateFlag = 8, kStateStep = 20, kStateWord = 28, kStateTimer = 32;
constexpr uint32_t kSlotDisplayMode = 208;

// Callees.
constexpr uint32_t kScreenFadeReset = 0x0C08F618, kScreenFadeStart = 0x0C08F6A6;   // screen_fade_start(mode, frames)
constexpr uint32_t kClearFlag0All = 0x0C122C3C;      // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kClearFlagsAll = 0x0C0E9070;      // sprite_layer_clear_flags_all_thunk
constexpr uint32_t kSpriteAlloc = 0x0C122798, kFreeAtPosition = 0x0C12287C;  // (layer, x, y, frame)
constexpr uint32_t kStatsPanels = 0x0C0EB57E;        // hud_draw_stats_panels(kind)
constexpr uint32_t kTeamStatsPanel = 0x0C0EB610;     // hud_draw_team_stats_panel(row, code, code, mode, ...)
constexpr uint32_t kDrawSidePanel = 0x0C0EBF4A;      // hud_draw_side_panel(side, first, second)
constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;    // gfx_set_slot_position(slot, x, y)
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C, kGroupReleaseAll = 0x0C0EC45C;
constexpr uint32_t kWaitModeGet = 0x0C1230DA, kWaitModeSet = 0x0C1230E0;
constexpr uint32_t kSetModeFromCode = 0x0C0F9590;    // player_set_mode_from_code(record, code)
constexpr uint32_t kPlaySe2 = 0x0C11603E, kPlaySe3 = 0x0C116052;
constexpr uint32_t kSideStateCheck = 0x0C0C22B4, kAnimFramePlayers = 0x0C0C219A, kNextGoalSetup = 0x0C0C3480;

constexpr uint32_t kCurrentSlot = 0x0C2DCEB8;        // word: index into the slot group table
constexpr uint32_t kSlotGroups = 0x0C165254;         // u32 group per slot
constexpr uint32_t kGoalIndex = 0x0C29E15A;          // byte: goal being replayed (1-based)
constexpr uint32_t kGoalRecords = 0x0C29E1A0;        // goal_record: 120 bytes per goal
constexpr uint32_t kGoalRecordBytes = 120;
constexpr uint32_t kGoalBits = 16;                   // goal record: bitfields word
constexpr uint32_t kSceneDone = 0x0C2E46F8;          // word

uint32_t options(ContextPointer context) { return load<uint32_t>(context.address + kCtxOptions); }
uint32_t state(ContextPointer context) { return load<uint32_t>(context.address + kCtxState); }
uint32_t timer(ContextPointer context) { return load<uint32_t>(state(context) + kStateTimer); }
void set_timer(ContextPointer context, uint32_t value) { store<uint32_t>(state(context) + kStateTimer, value); }
int32_t active_side(ContextPointer context) { return load<int8_t>(options(context) + kOptionsSide); }
uint32_t side_record(uint32_t opts, int32_t side) {
    return opts + kSideRecords + kSideRecordBytes * static_cast<uint32_t>(side);
}

void advance_step(ContextPointer context, int32_t steps) {
    const uint32_t s = state(context);
    store<int16_t>(s + kStateStep, static_cast<int16_t>(load<int16_t>(s + kStateStep) + steps));
}

// The timer is decremented; true when it was 0 before.
bool timer_ran_out(ContextPointer context) {
    const uint32_t s = state(context);
    const uint32_t value = load<uint32_t>(s + kStateTimer);
    store<uint32_t>(s + kStateTimer, value - 1);
    return value == 0;
}

// The timer is decremented; true when it was not positive before.
bool timer_was_not_positive(ContextPointer context) {
    const uint32_t s = state(context);
    const uint32_t value = load<uint32_t>(s + kStateTimer);
    store<uint32_t>(s + kStateTimer, value - 1);
    return static_cast<int32_t>(value) <= 0;
}

void set_display_mode(ContextPointer context, uint8_t mode) {
    store<uint8_t>(load<uint32_t>(context.address + kCtxSlotBlock) + kSlotDisplayMode, mode);
}

void clear_panel_layers() {
    for (const uint32_t layer : {0u, 1u, 2u, 3u, 5u}) call_game(kClearFlag0All, layer);
}

void fade(uint32_t mode, uint32_t frames) { call_game(kScreenFadeStart, mode, frames); }

uint32_t goal_record(uint32_t index) { return kGoalRecords + multiply_u16(index, kGoalRecordBytes); }

}  // namespace

// match_noop_hook: returns at once.
void noop_hook() {}

// match_step_jump_field20_near_anim_frame: jumps to the end screen handler of the current step (match state +20) in
// the table at 0C13A1DC, with the registers as they are.
void end_screen_step(ContextPointer context) {
    constexpr uint32_t kSteps = 0x0C13A1DC;
    const int32_t step = load<int16_t>(state(context) + kStateStep);
    tail_call_game(load<uint32_t>(kSteps + 4 * static_cast<uint32_t>(step)));
}

// match_anim_frame_wrapper: runs player_anim_frame for each of the 22 players whose record word +0 is set.
void anim_frame_players(ContextPointer context) {
    constexpr uint32_t kAnimFrame = 0x0C0DA840;
    GuestFrame frame(16);  // r11-r13 and pr
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + offset);
        if (load<uint32_t>(player) != 0) call_game(kAnimFrame, player);
        offset += 4;
        if (offset >= kPlayerBytes) break;
        loop_back_edge(0x0C0C21A8);
    }
}

// match_scene_reset_fade_and_layers: at timer 16 resets the screen fade, fades in (mode 2, 8 frames) and sets the
// mode record's mode from its code byte; at timer 7 clears the panel layers, the layer flags and the gauge layers,
// puts slots 2 and 3 at the origin, releases group 10 and the current slot's group and loads slot 2 and the mode
// record's slot. Steps on when the timer runs out.
void reset_fade_and_layers(ContextPointer context) {
    constexpr uint32_t kClearLayerFlags = 0x0C0E8BD0, kResetGaugeLayers = 0x0C0EC024;
    constexpr uint32_t kModeSlot = 10;
    GuestFrame frame(12);  // r13, pr and a local word
    const uint32_t t = timer(context);
    if (t == 16) {
        call_game(kScreenFadeReset);
        fade(2, 8);
        const uint32_t record = load<uint32_t>(context.address + kCtxModeRecord);
        store<uint32_t>(frame[0], record);
        call_game(kSetModeFromCode, load<uint32_t>(frame[0]), static_cast<uint32_t>(load<int8_t>(record)));
    } else if (t == 7) {
        clear_panel_layers();
        call_game(kClearLayerFlags);
        call_game(kResetGaugeLayers);
        call_game(kSetSlotPosition, 2u, 0u, 0u);
        call_game(kSetSlotPosition, 3u, 0u, 0u);
        call_game(kGroupReleaseAll, 10u);
        call_game(kGroupReleaseAll, load<uint32_t>(kSlotGroups + 4 * load<uint32_t>(kCurrentSlot)));
        call_game(kAssetSlotUpdate, 2u);
        const uint32_t slot = load<uint8_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeSlot);
        store<uint32_t>(kCurrentSlot, slot);
        call_game(kAssetSlotUpdate, load<uint32_t>(kSlotGroups + 4 * slot));
    }
    if (timer_ran_out(context)) advance_step(context, 1);
}

// match_side_state_check_stride36: 1 when the match kind (options +11) is 4, the active side's record has a zero
// halfword +4 and its kind byte +8 is not 37; otherwise 0.
uint32_t side_state_check(ContextPointer context) {
    constexpr uint32_t kSideCount = 4;
    constexpr int8_t kNoTeam = 37;
    const uint32_t opts = options(context);
    if (load<uint8_t>(opts + kOptionsKind) != 4) return 0;
    const uint32_t record = side_record(opts, load<int8_t>(opts + kOptionsSide));
    if (load<int16_t>(record + kSideCount) != 0) return 0;
    if (load<int8_t>(side_record(opts, load<int8_t>(opts + kOptionsSide)) + kSideKind) == kNoTeam) return 0;
    return 1;
}

// match_team_stats_and_close_session: the team statistics screen. With the state flag set: at timer 1190 draws the
// statistics row of goal record 7, at 1080 plays the active side's kind sound, and the kind's own lead time before
// 1080 sound 88; above 1 a button of an active side (options +60 / +96, masks at 0C192ED0 by the pad index of
// context +92 / +96, buttons context +68) cuts the timer to 1. Without the flag it draws stats panel set 0 at timer
// 60 unless the side check passed. When the timer reaches 0: after a passed check, marks the active side's eleven
// players, sets display mode 3, clears the display fields, sets bit 2 of the side record's +28 word and skips a
// step; with the flag, closes the active sessions, sets play phase 17 and ends with asset_group_release_all(2);
// otherwise starts the goal replays (goal index 0, timer 26, display mode 9) on the next step.
void team_stats_step(ContextPointer context) {
    constexpr uint32_t kGoalSevenRecord = 0x0C29E4E8;
    constexpr uint32_t kFieldA = 1286, kFieldB = 5382;
    constexpr uint32_t kKindSounds = 0x0C17B6FC, kKindLeads = 0x0C17B6F8, kKindEntryBytes = 8;
    constexpr uint32_t kSoundTime = 1080, kPanelTime = 1190;
    constexpr uint32_t kButtonMasks = 0x0C192ED0, kMaskEntryBytes = 44, kCtxButtons = 68;
    constexpr uint32_t kCtxPadA = 92, kCtxPadB = 96, kOptionsActiveA = 60, kOptionsActiveB = 96;
    constexpr uint32_t kCloseSideSession = 0x0C0ABFB4, kSetPlayPhase = 0x0C0BD8FA, kHudClearFields = 0x0C093476;
    constexpr uint32_t kPlayerFlags = 24, kPlayerFlagBits = 160, kPlayerTeamCode = 1228;
    constexpr uint32_t kSideFlags = 28;
    constexpr uint32_t kPlayersPerSide = 11;

    const auto pressed = [&](uint32_t padField) {
        for (uint32_t mask = 0; mask < 3; ++mask) {
            const uint32_t pad = load<uint32_t>(load<uint32_t>(context.address + padField));
            const uint32_t bits = load<uint32_t>(kButtonMasks + 4 * mask + multiply_32(pad, kMaskEntryBytes));
            if ((load<uint32_t>(context.address + kCtxButtons) & bits) != 0) return true;
        }
        return false;
    };

    bool releaseGroup = false;
    {
        SavedMacl savedMacl;
        GuestFrame frame(20);  // r12, r13, pr, macl and a local word
        const uint32_t passed = call_game<uint32_t>(kSideStateCheck);
        call_game(kAnimFramePlayers);
        if (load<int16_t>(state(context) + kStateFlag) != 0) {
            if (timer(context) == kPanelTime) {
                const uint32_t rowA = bitfield_extract_u32(kGoalSevenRecord + kGoalBits, kFieldA);
                const uint32_t rowB = bitfield_extract_u32(kGoalSevenRecord + kGoalBits, kFieldB);
                PushedWords pushed{10, 62};
                call_game(kTeamStatsPanel, 0u, rowA, rowB, 0u);
            }
            if (timer(context) == kSoundTime) {
                const uint32_t opts = options(context);
                store<uint32_t>(frame[0], opts);
                const int32_t kind = load<int8_t>(side_record(opts, load<int8_t>(opts + kOptionsSide)) + kSideKind);
                call_game(kPlaySe3, load<uint32_t>(kKindSounds + kKindEntryBytes * static_cast<uint32_t>(kind)));
            }
            {
                const uint32_t opts = options(context);
                const uint32_t t = timer(context);
                const int32_t kind = load<int8_t>(side_record(opts, load<int8_t>(opts + kOptionsSide)) + kSideKind);
                if (t == kSoundTime - load<uint32_t>(kKindLeads + kKindEntryBytes * static_cast<uint32_t>(kind)))
                    call_game(kPlaySe3, 88u);
            }
            if (static_cast<int32_t>(timer(context)) > 1) {
                bool cut = load<int8_t>(options(context) + kOptionsActiveA) != 0 && pressed(kCtxPadA);
                if (!cut) cut = load<int8_t>(options(context) + kOptionsActiveB) != 0 && pressed(kCtxPadB);
                if (cut) set_timer(context, 1);
            }
        } else if (timer(context) == 60 && (passed & 0xFF) == 0) {
            clear_panel_layers();
            call_game(kStatsPanels, 0u);
        }

        const uint32_t s = state(context);
        const uint32_t left = load<uint32_t>(s + kStateTimer) - 1;
        store<uint32_t>(s + kStateTimer, left);
        if (left == 0) {
            if ((passed & 0xFF) != 0) {
                for (uint32_t i = 0;;) {
                    const uint32_t index = multiply_s16(static_cast<uint32_t>(active_side(context)), kPlayersPerSide) + i;
                    const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * index);
                    ++i;
                    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kPlayerFlagBits);
                    store<uint32_t>(player + kPlayerTeamCode, static_cast<uint32_t>(active_side(context) + 26));
                    if (static_cast<int32_t>(i) >= static_cast<int32_t>(kPlayersPerSide)) break;
                    loop_back_edge(0x0C0C2A12);
                }
                set_display_mode(context, 3);
                call_game(kHudClearFields, load<uint32_t>(context.address + kCtxDisplay));
                const uint32_t opts = options(context);
                const uint32_t record = side_record(opts, load<int8_t>(opts + kOptionsSide));
                store<uint32_t>(record + kSideFlags, load<uint32_t>(record + kSideFlags) | 4);
                set_timer(context, 120);
                advance_step(context, 2);
            } else if (load<int16_t>(state(context) + kStateFlag) != 0) {
                if (load<int8_t>(options(context) + kOptionsActiveA) != 0) call_game(kCloseSideSession, 0u);
                if (load<int8_t>(options(context) + kOptionsActiveB) != 0) call_game(kCloseSideSession, 1u);
                call_game(kClearFlag0All, 0u);
                call_game(kSetPlayPhase, 17u);
                releaseGroup = true;
            } else {
                store<uint8_t>(kGoalIndex, 0);
                set_timer(context, 26);
                set_display_mode(context, 9);
                advance_step(context, 1);
            }
        }
    }
    if (releaseGroup) tail_call_game(kGroupReleaseAll, 2u);
}

// match_asset_wait_fade_reset: the goal replay screen. Holds the asset wait mode at -2 meanwhile (restored at the
// end). While the timer runs it acts on its values: 85 draws the panels of the goal (stats set by goal index, the
// last one also arming the 60-frame panel timer 0C25B788 or ending the list), 25 fades out, 15 holds the timer while
// the panel timer runs on goal 4, 5 clears layer 4, 3 sets up the next goal or leaves the screen, 0 starts the
// replay of the current goal. With the timer at 0 it runs the replay playback and restarts the timer at 86 when it
// ends.
void wait_fade_reset(ContextPointer context) {
    constexpr uint32_t kPanelTimer = 0x0C25B788;
    constexpr uint32_t kSetStateBytes = 0x0C0C85FA, kPlaceScaledPanels = 0x0C0EA02E, kResetPowerGauge = 0x0C08E41C;
    constexpr uint32_t kGoalNetReset = 0x0C0CB07C, kInitGoalReplaySlot = 0x0C0D2AB8;
    constexpr uint32_t kStartGoalPlayback = 0x0C0D0038, kPlaybackStep = 0x0C0D0380;
    constexpr uint32_t kLoadSound = 0x0C1246BC, kPlayTrack = 0x0C115FE4;
    constexpr uint32_t kFieldA = 1286, kFieldB = 5382;
    constexpr uint32_t kSoundFlags = 0x0C2E4735;
    constexpr uint32_t kLongMatch = 6;

    uint32_t savedMode;
    {
        SavedMacl savedMacl;
        GuestFrame frame(32);  // r9-r13, pr, macl and a local word
        savedMode = call_game<uint32_t>(kWaitModeGet);
        store<uint32_t>(frame[0], savedMode);
        call_game(kWaitModeSet, static_cast<uint32_t>(-2));
        uint32_t goals = load<uint8_t>(options(context) + kOptionsKind);
        if (static_cast<int32_t>(goals) > 4) goals = load<uint8_t>(options(context) + kOptionsKind) - 1;
        const int32_t end = static_cast<int32_t>(goals + 1);
        const auto at_end = [&]() { return static_cast<int32_t>(load<uint8_t>(kGoalIndex)) >= end; };

        if (timer(context) == 0) {
            if (load<int8_t>(kGoalIndex) != 0 && call_game<uint32_t>(kPlaybackStep) != 0) set_timer(context, 86);
        } else {
            const uint32_t s = state(context);
            const uint32_t t = load<uint32_t>(s + kStateTimer) - 1;
            store<uint32_t>(s + kStateTimer, t);
            if (t == 85) {
                clear_panel_layers();
                switch (load<uint8_t>(kGoalIndex)) {
                case 1: call_game(kStatsPanels, 1u); break;
                case 2: call_game(kStatsPanels, 2u); break;
                case 3: call_game(kStatsPanels, 3u); break;
                case 4:
                    call_game(kStatsPanels, 4u);
                    store<uint32_t>(kPanelTimer, 60);
                    break;
                case 5:
                    call_game(kStatsPanels, 5u);
                    store<uint8_t>(kGoalIndex, static_cast<uint8_t>(load<int8_t>(options(context) + kOptionsKind) + 1));
                    break;
                default: break;
                }
                set_display_mode(context, 100);
            } else if (t == 25) {
                call_game(kScreenFadeReset);
                fade(18, 20);
            } else if (t == 15) {
                if (load<uint8_t>(options(context) + kOptionsKind) != kLongMatch &&
                    load<uint8_t>(kGoalIndex) - 1 == 3 && static_cast<int32_t>(load<uint32_t>(kPanelTimer)) > 0) {
                    store<uint32_t>(kPanelTimer, load<uint32_t>(kPanelTimer) - 1);
                    set_timer(context, timer(context) + 1);
                }
            } else if (t == 5) {
                call_game(kClearFlag0All, 4u);
                store<uint32_t>(kSceneDone, 0);
            } else if (t == 3) {
                store<uint8_t>(kGoalIndex, static_cast<uint8_t>(load<int8_t>(kGoalIndex) + 1));
                if (!at_end()) {
                    call_game(kNextGoalSetup);
                } else {
                    advance_step(context, 3);
                    if (load<uint8_t>(options(context) + kOptionsKind) == kLongMatch)
                        set_timer(context, timer(context) + 110);
                    else
                        set_timer(context, timer(context) + 200);
                    call_game(kClearFlag0All, 4u);
                }
            } else if (t == 0) {
                call_game(kClearFlagsAll);
                if (!at_end()) {
                    call_game(kSetStateBytes, 0u, 0u, 0u, 0u);
                    const uint32_t record = goal_record(load<uint8_t>(kGoalIndex));
                    const uint32_t side = load<uint8_t>(kGoalIndex) - 1;
                    call_game(kPlaceScaledPanels);
                    call_game(kResetPowerGauge);
                    const uint32_t second = bitfield_extract_u32(record + kGoalBits, kFieldB);
                    const uint32_t first = bitfield_extract_u32(record + kGoalBits, kFieldA);
                    call_game(kDrawSidePanel, side, first, second);
                    call_game(kGoalNetReset);
                    call_game(kInitGoalReplaySlot, load<uint32_t>(context.address + kCtxSlotBlock));
                    if (static_cast<int32_t>(goals) > 4)
                        call_game(kStartGoalPlayback, 1u, static_cast<uint32_t>(load<uint8_t>(kGoalIndex)), 5u);
                    else
                        call_game(kStartGoalPlayback, 1u, static_cast<uint32_t>(load<uint8_t>(kGoalIndex)), 6u);
                    fade(3, 20);
                    store<uint32_t>(kSceneDone, 1);
                    if (side == 0 && (load<uint8_t>(kSoundFlags) & 4) != 0) {
                        call_game(kLoadSound, 479u, 11u, 4u);
                        call_game(kPlayTrack, 27u);
                    }
                }
            }
        }
        savedMode = load<uint32_t>(frame[0]);
    }
    tail_call_game(kWaitModeSet, savedMode);
}

// match_asset_wait_fade_step: holds the asset wait mode at -2 (restored at the end). Unless the match kind is 6, at
// timer 200 fades (mode 2, 20 frames) and at 180 draws stats panel set 5 and fades in (mode 3). When the timer is
// spent, steps on with timer 340 and fades (mode 2).
void wait_fade_step(ContextPointer context) {
    constexpr uint32_t kLongMatch = 6;
    uint32_t savedMode;
    {
        GuestFrame frame(12);  // r13, pr and a local word
        savedMode = call_game<uint32_t>(kWaitModeGet);
        store<uint32_t>(frame[0], savedMode);
        call_game(kWaitModeSet, static_cast<uint32_t>(-2));
        if (load<uint8_t>(options(context) + kOptionsKind) != kLongMatch) {
            const uint32_t t = timer(context);
            if (t == 200) {
                fade(2, 20);
            } else if (t == 180) {
                call_game(kClearFlagsAll);
                call_game(kStatsPanels, 5u);
                fade(3, 20);
            }
        }
        if (timer_was_not_positive(context)) {
            advance_step(context, 1);
            set_timer(context, 340);
            fade(2, 20);
        }
        savedMode = load<uint32_t>(frame[0]);
    }
    tail_call_game(kWaitModeSet, savedMode);
}

// match_asset_wait_screen_step: holds the asset wait mode at -2 (restored at the end); at timer 320 draws stats panel
// set 6 and fades in (mode 3, 20 frames). When the timer is spent, steps on with timer 340 and fades (mode 2).
void wait_screen_step(ContextPointer context) {
    uint32_t savedMode;
    {
        GuestFrame frame(8);  // pr and a local word
        savedMode = call_game<uint32_t>(kWaitModeGet);
        store<uint32_t>(frame[0], savedMode);
        call_game(kWaitModeSet, static_cast<uint32_t>(-2));
        if (timer(context) == 320) {
            call_game(kClearFlagsAll);
            call_game(kStatsPanels, 6u);
            fade(3, 20);
        }
        if (timer_was_not_positive(context)) {
            advance_step(context, 1);
            set_timer(context, 340);
            fade(2, 20);
        }
        savedMode = load<uint32_t>(frame[0]);
    }
    tail_call_game(kWaitModeSet, savedMode);
}

// match_sprite_slot_alloc_free: animates the players; at timer 120 frees the centred frame 19125 on layer 0, at 118
// plays sounds 282 and 283 and places frame 19131 centred, at 116 plays sound 114. When the timer runs out, calls the
// panel slots hook (0, 41, 63, 45, 1) and steps on with timer 30.
void sprite_slot_step(ContextPointer context) {
    constexpr uint32_t kPanelSlotsHook = 0x0C116BE4;
    GuestFrame frame(4);  // pr
    call_game(kAnimFramePlayers);
    const uint32_t t = timer(context);
    if (t == 120) {
        const uint32_t entry = sprite_layout(2741);  // frame 19125
        const int32_t x = (80 - static_cast<int32_t>(load<uint8_t>(entry + 4))) / 2;
        const int32_t y = 55 - static_cast<int32_t>(load<uint8_t>(entry + 5));
        call_game(kFreeAtPosition, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), 19125u);
    } else if (t == 118) {
        call_game(kPlaySe2, 282u);
        call_game(kPlaySe2, 283u);
        const uint32_t entry = sprite_layout(2747);  // frame 19131
        const int32_t x = (80 - static_cast<int32_t>(load<uint8_t>(entry + 4))) / 2;
        const int32_t y = (60 - static_cast<int32_t>(load<uint8_t>(entry + 5))) / 2 - 3;
        call_game(kSpriteAlloc, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), 19131u);
    } else if (t == 116) {
        call_game(kPlaySe3, 114u);
    }
    if (timer_ran_out(context)) {
        {
            PushedWords pushed{1};
            call_game(kPanelSlotsHook, 0u, 41u, 63u, 45u);
        }
        set_timer(context, 30);
        advance_step(context, 1);
    }
}

// match_scene_release_handles: calls the step hook with a cleared word it may set. At timer 30 puts slots 2 and 3 at
// the origin and fades (mode 2, 10 frames); at 20 releases the scene handles, sets slot value 37 for the other side
// and stores the mode record's value; at 10 updates the slot roles (1 for side 0) and reads the state bytes. When
// the hook left the word clear and the timer runs out: slots 2 and 3 at the origin, every player marked (+0 = 1) and
// those of the other side given part code 37 and set up, the sound queues reset, slot 2 selected, state +28 = 45,
// the scene marked done and group 2 released.
void release_handles_step(ContextPointer context) {
    constexpr uint32_t kSceneStepHook = 0x0C116BB0, kReleaseSceneHandles = 0x0C0A85F0;
    constexpr uint32_t kSetSlotValue = 0x0C0AC1FC, kStoreModeValue = 0x0C0F9554;
    constexpr uint32_t kUpdateSlotRoles = 0x0C0AC22C, kReadStateBytes = 0x0C0F94FA;
    constexpr uint32_t kPlayerSetupParts = 0x0C0DFB14, kQueuesReset = 0x0C0765CA, kSelectSlot = 0x0C09A972;
    constexpr uint32_t kPlayerSide = 14, kPlayerParts = 16;
    constexpr uint8_t kNoTeamParts = 37;
    GuestFrame frame(32);  // r9-r13, pr and two local words
    store<uint32_t>(frame[0], 0);
    call_game(kSceneStepHook, frame[0]);
    const uint32_t t = timer(context);
    if (t == 30) {
        call_game(kSetSlotPosition, 2u, 0u, 0u);
        call_game(kSetSlotPosition, 3u, 0u, 0u);
        fade(2, 10);
    } else if (t == 20) {
        call_game(kReleaseSceneHandles);
        call_game(kSetSlotValue, static_cast<uint32_t>(active_side(context) ^ 1), 37u);
        call_game(kStoreModeValue, load<uint32_t>(context.address + kCtxModeRecord));
    } else if (t == 10) {
        const uint32_t first = active_side(context) == 0 ? 1 : 0;
        store<uint32_t>(frame[4], first);
        call_game(kUpdateSlotRoles, first);
        call_game(kReadStateBytes, load<uint32_t>(context.address + kCtxModeRecord));
    }
    if (load<uint32_t>(frame[0]) != 0 || !timer_ran_out(context)) return;

    call_game(kSetSlotPosition, 2u, 0u, 0u);
    call_game(kSetSlotPosition, 3u, 0u, 0u);
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + offset);
        store<uint32_t>(player, 1);
        if (load<int8_t>(player + kPlayerSide) == (active_side(context) ^ 1)) {
            store<uint8_t>(player + kPlayerParts, kNoTeamParts);
            call_game(kPlayerSetupParts, player);
        }
        offset += 4;
        if (offset >= kPlayerBytes) break;
        loop_back_edge(0x0C0C319A);
    }
    call_game(kQueuesReset);
    call_game(kSelectSlot, 2u);
    store<uint32_t>(state(context) + kStateWord, 45);
    store<uint32_t>(kSceneDone, 1);
    call_game(kGroupReleaseAll, 2u);
}

// match_group_release_slot_update: sets up the replay of the current goal (goal_record + 120 * goal index): the
// display clock from the record (+20), the mode record's mode from its code and then from the record's field at +10,
// the slot groups, the slot values and part codes of both sides (+16 bitfields; sides with team 37 keep their
// flags), the two side flags at 0C2C023C / 0C2C0240 and 0C2C0244, the side setting bits, the record's byte bits
// copied to options +43 / +79, the players' state and poses, and display mode 10.
void next_goal_setup(ContextPointer context) {
    constexpr uint32_t kApplyClock = 0x0C09311C, kDisplayStepThunk = 0x0C092FCC;
    constexpr uint32_t kSetSlotValue = 0x0C0AC1FC, kPlayerSetupParts = 0x0C0DFB14;
    constexpr uint32_t kApplySideSettingBits = 0x0C0D1EFC, kStoreByteIfChanged = 0x0C0F9532;
    constexpr uint32_t kReadStateBytes = 0x0C0F94FA, kRefreshPoses = 0x0C092784;
    constexpr uint32_t kHookB = 0x0C116BD4, kHookA = 0x0C116B94, kResetPlayerTables = 0x0C0E137A;
    constexpr uint32_t kBannerPair = 0x0C09A99C;
    constexpr uint32_t kFlagA = 0x0C2C023C, kFlagB = 0x0C2C0240, kFlagBoth = 0x0C2C0244;
    constexpr uint32_t kRecordClock = 20, kRecordMode = 10, kRecordBitsA = 16, kRecordBitsB = 18;
    constexpr uint32_t kModeField = 4, kFieldA = 1286, kFieldB = 5382, kFlagFieldA = 2818, kFlagFieldB = 6914;
    constexpr uint32_t kModeSlot = 10, kPlayerParts = 16;
    constexpr uint32_t kOptionsTeamA = 44, kOptionsTeamB = 80, kOptionsBitsA = 43, kOptionsBitsB = 79;
    constexpr int8_t kNoTeam = 37;
    constexpr int32_t kFirstSideB = 11, kPlayers = 22;

    SavedMacl savedMacl;
    GuestFrame frame(40);  // r8-r13, pr, macl and two local words
    const uint32_t record = goal_record(load<uint8_t>(kGoalIndex));
    call_game(kApplyClock, load<uint32_t>(context.address + kCtxDisplay), load<uint32_t>(record + kRecordClock));
    call_game(kDisplayStepThunk, load<uint32_t>(context.address + kCtxDisplay));
    const uint32_t modeRecord = load<uint32_t>(context.address + kCtxModeRecord);
    store<uint32_t>(frame[0], modeRecord);
    call_game(kSetModeFromCode, load<uint32_t>(frame[0]), static_cast<uint32_t>(load<int8_t>(modeRecord)));
    call_game(kGroupReleaseAll, load<uint32_t>(kSlotGroups + 4 * load<uint32_t>(kCurrentSlot)));
    const uint32_t slot = load<uint8_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeSlot);
    store<uint32_t>(kCurrentSlot, slot);
    call_game(kAssetSlotUpdate, load<uint32_t>(kSlotGroups + 4 * slot));
    call_game(kSetModeFromCode, load<uint32_t>(context.address + kCtxModeRecord),
              bitfield_extract_s16(record + kRecordMode, kModeField));
    call_game(kSetSlotValue, 0u, bitfield_extract_u32(record + kGoalBits, kFieldA));
    call_game(kSetSlotValue, 1u, bitfield_extract_u32(record + kGoalBits, kFieldB));

    store<uint32_t>(frame[4], kFlagB);
    store<uint32_t>(frame[0], kFlagA);
    for (int32_t i = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * static_cast<uint32_t>(i));
        store<uint32_t>(player, 1);
        if (i >= kFirstSideB) {
            store<uint8_t>(player + kPlayerParts, static_cast<uint8_t>(bitfield_extract_u32(record + kGoalBits, kFieldB)));
            if (load<int8_t>(options(context) + kOptionsTeamB) != kNoTeam) {
                const uint32_t flag = load<uint32_t>(frame[4]);
                store<uint32_t>(frame[0] - 4, flag);  // pushed across the extract
                store<uint32_t>(flag, bitfield_extract_u32(record + kGoalBits, kFlagFieldB) & 1);
            }
        } else {
            store<uint8_t>(player + kPlayerParts, static_cast<uint8_t>(bitfield_extract_u32(record + kGoalBits, kFieldA)));
            if (load<int8_t>(options(context) + kOptionsTeamA) != kNoTeam) {
                const uint32_t flag = load<uint32_t>(frame[0]);
                store<uint32_t>(frame[0] - 4, flag);  // pushed across the extract
                store<uint32_t>(flag, bitfield_extract_u32(record + kGoalBits, kFlagFieldA) & 1);
            }
        }
        call_game(kPlayerSetupParts, player);
        ++i;
        if (i >= kPlayers) break;
        loop_back_edge(0x0C0C3528);
    }
    const uint32_t flagA = bitfield_extract_u32(record + kGoalBits, kFlagFieldA);
    store<uint32_t>(frame[0] - 4, flagA);  // pushed across the extract
    const uint32_t flagB = bitfield_extract_u32(record + kGoalBits, kFlagFieldB);
    if (((flagB | flagA) & 2) == 2) store<uint32_t>(kFlagBoth, 1);
    call_game(kApplySideSettingBits, record, 1u);
    call_game(kApplySideSettingBits, record, 0u);
    call_game(kStoreByteIfChanged, load<uint32_t>(context.address + kCtxModeRecord),
              bitfield_extract_s16(record + kRecordMode, kModeField));
    store<uint8_t>(options(context) + kOptionsBitsA, (load<int8_t>(record + kRecordBitsB) & 4) != 0 ? 1 : 0);
    store<uint8_t>(options(context) + kOptionsBitsB, (load<int8_t>(record + kRecordBitsA) & 4) != 0 ? 1 : 0);
    call_game(kReadStateBytes, load<uint32_t>(context.address + kCtxModeRecord));
    call_game(kRefreshPoses);
    call_game(kHookB);
    call_game(kHookA);
    call_game(kResetPlayerTables);
    call_game(kBannerPair);
    set_display_mode(context, 10);
}

// match_event_track_and_panels: the step that lines the teams up after a match. Applies the display clock when the
// display record's byte +173 is clear, clears the other side record's +28 word, places the scaled panels, begins an
// event track at (0, 0.11408, 2), clears the active team's pending roles and sets up the 22 players: the active
// team's 11 (from team +4) are reset and placed in two rows (six at z -1, five at z 0, x by row position, spread
// wider and facing set when 0C2855CC is set) with their line-up animations; the others get record word 0. Then the
// goal replay slot, display bytes 13 / 0, a timer of 1200 (state flag) or 180 (no flag; also the title sprite
// 19125), the level meter unless the side check passed, the line-up music by side kind, sound flags and match kind
// (or, for a finished cup side, timer 30, display mode 4 and step 3), fade 3, the 0C2E1F88 word 2, bit 4 of options
// +64 / +100 cleared, goal points 0, the next step, cue 8, sound 124 and the result bit of 0C2DB4B4 +48 (0x20 no
// team, 0x40 active side won, 0x80 lost). Ends by jumping to the new step's handler.
void event_track_and_panels(ContextPointer context) {
    constexpr uint32_t kApplyClock = 0x0C09311C;        // hud_display_apply_clock(display, clock)
    constexpr uint32_t kDisplayStateStep = 0x0C093C18;  // hud_display_state_step(display)
    constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E;
    constexpr uint32_t kBeginEventTrack = 0x0C070E30;   // match_begin_event_track(ctx +4; x, y, z)
    constexpr uint32_t kClearPendingRoles = 0x0C0FDDF0; // team_clear_pending_roles(team)
    constexpr uint32_t kPoseRecordInit = 0x0C0DA3DC, kResetState = 0x0C0E5374;
    constexpr uint32_t kAnimSet = 0x0C0DA4E0, kAnimFrame = 0x0C0DA840;  // player_anim_set(player, id, flags; a, b)
    constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;
    constexpr uint32_t kInitGoalReplaySlot = 0x0C0D2AB8, kRefreshLevelMeter = 0x0C0CD8D8;
    constexpr uint32_t kLoadSound = 0x0C1246BC, kPlayTrack = 0x0C115FE4;  // snd_channel_load_sound(id, 11, 4)
    constexpr uint32_t kActiveSideReady = 0x0C0AD388, kCue8 = 0x0C115F4A;
    constexpr uint32_t kSteps = 0x0C13A1DC;
    constexpr uint32_t kCtxTrack = 4, kCtxTeams = 76;
    constexpr uint32_t kDisplayClockDone = 173, kDisplayClockFlag = 172, kDisplayClock = 168;
    constexpr uint32_t kSideFlags = 28, kTeamCount = 4;
    constexpr uint32_t kLineupAnims = 0x0C139FF4;       // u32 animation ids: three back-row, then three front-row
    constexpr uint32_t kTeamFocus = 0x0C2E46FC;         // word: player slot in focus (-2: none)
    constexpr uint32_t kWideLineup = 0x0C2855CC;        // word
    constexpr uint32_t kSoundFlags = 0x0C2E4735;        // byte
    constexpr uint32_t kSceneWord = 0x0C2E1F88, kGoalPoints = 0x0C2E4878, kResultFlags = 0x0C2DB4B4;
    constexpr uint32_t kPlayerFacing = 44, kPlayerFlags = 24, kPlayerSlot = 12, kPlayerRole = 17;
    constexpr uint32_t kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144, kPlayerTeamCode = 1228, kPlayerTeam = 3328;
    constexpr uint32_t kOptionsClearA = 64, kOptionsClearB = 100, kOptionsWinner = 35, kResultBits = 48;
    constexpr uint32_t kSlotBlockByte = 206;
    constexpr int8_t kNoTeam = 37;
    const float kBackRowOffset = -0x1.4p+1f;     // -2.5 (0xC0200000)
    const float kFrontRowOffset = -0x1.0p+1f;    // -2 (0xC0000000)
    const float kNarrowBack = 0x1.333332p-1f;    // 0.6 (0x3F199999)
    const float kWideFront = 0x1.199998p+0f;     // 1.1 (0x3F8CCCCC)
    const float kNarrowFront = 0x1.999998p-1f;   // 0.8 (0x3F4CCCCC)
    const float kTrackY = 0x1.D3458Cp-4f;        // 0.11408 (0x3DE9A2C6)

    {
        const GuestFrame frame(56);  // r8-r13, fr12-fr15, pr and three local words
        const uint32_t team =
            load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(active_side(context)));
        if (load<int8_t>(load<uint32_t>(context.address + kCtxDisplay) + kDisplayClockDone) == 0) {
            store<uint8_t>(load<uint32_t>(context.address + kCtxDisplay) + kDisplayClockFlag, 0);
            const uint32_t display = load<uint32_t>(context.address + kCtxDisplay);
            store<uint32_t>(frame[0], display);
            call_game(kApplyClock, load<uint32_t>(frame[0]), load<uint32_t>(display + kDisplayClock));
            call_game(kDisplayStateStep, load<uint32_t>(context.address + kCtxDisplay));
        }
        {
            const uint32_t opts = options(context);
            store<uint32_t>(side_record(opts, 1 - load<int8_t>(opts + kOptionsSide)) + kSideFlags, 0);
        }
        call_game(kPlaceScaledPanels);
        call_game(kBeginEventTrack, load<uint32_t>(context.address + kCtxTrack), 0.0f, kTrackY, 1.0f + 1.0f);
        call_game(kClearPendingRoles, team);

        const int32_t count = load<int32_t>(team + kTeamCount);
        store<uint32_t>(frame[4], static_cast<uint32_t>(count + 11));
        store<uint32_t>(frame[8], static_cast<uint32_t>(count + 6));
        store<uint32_t>(frame[0], kLineupAnims);
        for (int32_t i = 0;;) {
            const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * static_cast<uint32_t>(i));
            if (i < count || i >= load<int32_t>(frame[4])) {
                store<uint32_t>(player, 0);
            } else {
                call_game(kPoseRecordInit, player);
                call_game(kResetState, load<uint32_t>(player + kPlayerTeam),
                          static_cast<uint32_t>(load<int8_t>(player + kPlayerSlot)));
                if (load<int32_t>(kTeamFocus) == -2 || load<int32_t>(kTeamFocus) == load<int8_t>(player + kPlayerSlot)) {
                    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & static_cast<uint32_t>(-161));
                    store<uint32_t>(player + kPlayerTeamCode, static_cast<uint32_t>(-2));
                } else {
                    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | 0xA0);
                    store<uint32_t>(player + kPlayerTeamCode, load<uint32_t>(kTeamFocus));
                }
                if (load<uint32_t>(kWideLineup) != 0) {
                    store<uint32_t>(player + kPlayerFacing, 8192);
                    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | 0x20);
                    store<uint32_t>(player + kPlayerTeamCode, 28);
                } else {
                    store<uint32_t>(player + kPlayerFacing, 0);
                }
                store<float>(player + kPlayerY, 0.0f);
                const uint32_t wide = load<uint32_t>(kWideLineup);
                const int32_t position = i - count;
                uint32_t anim;
                if (i < load<int32_t>(frame[8])) {
                    if (wide != 0) {
                        store<float>(player + kPlayerX, (static_cast<float>(position) + kBackRowOffset) * 1.0f);
                        if (load<float>(player + kPlayerX) > 0.0f) {
                            store<uint32_t>(player + kPlayerFacing, 0u - load<uint32_t>(player + kPlayerFacing));
                        }
                    } else {
                        store<float>(player + kPlayerX, (static_cast<float>(position) + kBackRowOffset) * kNarrowBack);
                    }
                    store<float>(player + kPlayerZ, -1.0f);
                    if (i == count) {
                        anim = 2;
                    } else {
                        anim = load<int8_t>(player + kPlayerRole) == 2 ? 1 : 0;
                    }
                    call_game(kAnimSet, player, load<uint32_t>(load<uint32_t>(frame[0]) + 4 * anim + 12),
                              load<uint32_t>(player + kPlayerFlags), 1.0f, 1.0f);
                } else {
                    const int32_t front = position - 6;
                    if (wide != 0) {
                        store<float>(player + kPlayerX, (static_cast<float>(front) + kFrontRowOffset) * kWideFront);
                        store<uint32_t>(player + kPlayerFacing, 0.0f > load<float>(player + kPlayerX) ? 14336u : 51200u);
                    } else {
                        store<float>(player + kPlayerX, (static_cast<float>(front) + kFrontRowOffset) * kNarrowFront);
                    }
                    store<float>(player + kPlayerZ, 0.0f);
                    if (load<int8_t>(player + kPlayerRole) == 2) {
                        anim = 0;
                    } else {
                        anim = op_ftrc(call_game<float>(kRandFloatAbs) * (1.0f + 1.0f));
                    }
                    call_game(kAnimSet, player, load<uint32_t>(load<uint32_t>(frame[0]) + 4 * anim),
                              load<uint32_t>(player + kPlayerFlags), 1.0f, 1.0f);
                }
                call_game(kAnimFrame, player);
            }
            ++i;
            if (i >= 22) break;
            loop_back_edge(0x0C0C23BE);
        }

        call_game(kInitGoalReplaySlot, load<uint32_t>(context.address + kCtxSlotBlock));
        store<uint8_t>(load<uint32_t>(context.address + kCtxSlotBlock) + kSlotBlockByte, 13);
        store<uint8_t>(load<uint32_t>(context.address + kCtxSlotBlock) + kSlotDisplayMode, 0);
        set_timer(context, load<int16_t>(state(context) + kStateFlag) != 0 ? 1200 : 180);
        if (load<int16_t>(state(context) + kStateFlag) == 0) {
            constexpr uint32_t kTitleLayout = 2741, kTitleFrame = 19125;
            const int32_t x = (80 - static_cast<int32_t>(load<uint8_t>(sprite_layout(kTitleLayout) + 4))) / 2;
            const int32_t y = 55 - static_cast<int32_t>(load<uint8_t>(sprite_layout(kTitleLayout) + 5));
            call_game(kSpriteAlloc, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kTitleFrame);
        }
        if ((call_game<uint32_t>(kSideStateCheck) & 0xFF) == 0) call_game(kRefreshLevelMeter);

        // The line-up music.
        enum class Music { Cup, Kind, Done };
        Music music = Music::Kind;
        uint32_t track = 0;
        const auto active_kind = [&] { return load<int8_t>(side_record(options(context), active_side(context)) + kSideKind); };
        if ((call_game<uint32_t>(kSideStateCheck) & 0xFF) == 1 && active_kind() != kNoTeam) {
            call_game(kLoadSound, 462u, 11u, 4u);
            track = 10;
        } else if (active_kind() == kNoTeam) {
            call_game(kLoadSound, 478u, 11u, 4u);
            call_game(kPlayTrack, 26u);
            store<uint8_t>(kSoundFlags, load<uint8_t>(kSoundFlags) | 2);
            music = Music::Done;
        } else {
            const uint32_t flags = load<uint8_t>(kSoundFlags);
            if ((flags & 4) != 0) {
                call_game(kLoadSound, 465u, 11u, 4u);
                track = 13;
            } else if ((flags & 16) != 0) {
                call_game(kLoadSound, 478u, 11u, 4u);
                track = 26;
            } else if ((flags & 1) != 0 || (flags & 8) != 0) {
                call_game(kLoadSound, 462u, 11u, 4u);
                track = 10;
            } else {
                const uint32_t opts = options(context);
                if ((load<uint32_t>(side_record(opts, load<int8_t>(opts + kOptionsSide)) + kSideFlags) & 4) != 0 &&
                    load<uint8_t>(opts + kOptionsKind) == 4) {
                    music = Music::Cup;
                } else if ((call_game<uint32_t>(kActiveSideReady) & 0xFF) != 0) {
                    call_game(kLoadSound, 582u, 11u, 4u);
                    track = 57;
                } else {
                    const uint32_t kind = load<uint8_t>(options(context) + kOptionsKind);
                    if (kind == 6) {
                        call_game(kLoadSound, 476u, 11u, 4u);
                        track = 24;
                    } else if (kind == 5) {
                        call_game(kLoadSound, 477u, 11u, 4u);
                        track = 25;
                    } else {
                        call_game(kLoadSound, 475u, 11u, 4u);
                        track = 23;
                    }
                }
            }
        }
        if (music == Music::Kind) {
            call_game(kPlayTrack, track);
        } else if (music == Music::Cup) {
            set_timer(context, 30);
            store<uint8_t>(load<uint32_t>(context.address + kCtxSlotBlock) + kSlotDisplayMode, 4);
            store<uint16_t>(state(context) + kStateStep, 3);
        }

        fade(3, 1);
        store<uint32_t>(kSceneWord, 2);
        store<uint32_t>(options(context) + kOptionsClearA, load<uint32_t>(options(context) + kOptionsClearA) & static_cast<uint32_t>(-17));
        store<uint32_t>(options(context) + kOptionsClearB, load<uint32_t>(options(context) + kOptionsClearB) & static_cast<uint32_t>(-17));
        store<uint32_t>(kGoalPoints, 0);
        store<uint16_t>(state(context) + kStateStep, static_cast<uint16_t>(load<int16_t>(state(context) + kStateStep) + 1));
        call_game(kCue8);
        call_game(kPlaySe3, 124u);
        const uint32_t opts = options(context);
        uint32_t result;
        if (load<int8_t>(side_record(opts, load<int8_t>(opts + kOptionsSide)) + kSideKind) == kNoTeam) {
            result = 0x20;
        } else if (load<int8_t>(options(context) + kOptionsSide) ==
                   static_cast<int32_t>(load<uint8_t>(options(context) + kOptionsWinner))) {
            result = 0x40;
        } else {
            result = 0x80;
        }
        store<uint32_t>(kResultFlags + kResultBits, load<uint32_t>(kResultFlags + kResultBits) | result);
    }
    const int32_t step = load<int16_t>(state(context) + kStateStep);
    tail_call_game(load<uint32_t>(kSteps + 4 * static_cast<uint32_t>(step)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C116B60, match_noop_hook, game::match::noop_hook)
VS2_GAME_FUNCTION(0x0C0C218C, match_step_jump_field20_near_anim_frame, game::match::end_screen_step)
VS2_GAME_FUNCTION(0x0C0C219A, match_anim_frame_wrapper, game::match::anim_frame_players)
VS2_GAME_FUNCTION(0x0C0C21CA, match_scene_reset_fade_and_layers, game::match::reset_fade_and_layers)
VS2_GAME_FUNCTION(0x0C0C22B4, match_side_state_check_stride36, game::match::side_state_check)
VS2_GAME_FUNCTION(0x0C0C2828, match_team_stats_and_close_session, game::match::team_stats_step)
VS2_GAME_FUNCTION(0x0C0C2AFC, match_asset_wait_fade_reset, game::match::wait_fade_reset)
VS2_GAME_FUNCTION(0x0C0C2DE8, match_asset_wait_fade_step, game::match::wait_fade_step)
VS2_GAME_FUNCTION(0x0C0C2E60, match_asset_wait_screen_step, game::match::wait_screen_step)
VS2_GAME_FUNCTION(0x0C0C2FB0, match_sprite_slot_alloc_free, game::match::sprite_slot_step)
VS2_GAME_FUNCTION(0x0C0C30B4, match_scene_release_handles, game::match::release_handles_step)
VS2_GAME_FUNCTION(0x0C0C3480, match_group_release_slot_update, game::match::next_goal_setup)
VS2_GAME_FUNCTION(0x0C0C2318, match_event_track_and_panels, game::match::event_track_and_panels)
