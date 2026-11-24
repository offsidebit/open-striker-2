// Steps 2 and 3 of game phase 8 (the saved goals viewer; handler table 0C1351F8, scene_saved_goals_step_dispatch),
// run on the match controller. Step 2 runs the memory card screen of saved goals (vmu_saved_goals_screen_step);
// when the player picks a goal, it sets the match up as the goal record describes (sides, clock) and plays the
// goal's replay, over and over; when the player leaves, step 3 goes back to the mode selection.
//
// Goal records are 120 bytes each from 0C29E1A0; the byte 0C29E16A is the index of the one being viewed. A record's
// halfword +12 packs a 2-bit field per side (side 0 the top two bits, side 1 the next two): its bit 0 says the
// side is present, its bit 1 that the side is highlighted. Its word +16 holds a 6-bit team per side (5 and 21 bits
// from the top) and its word +20 the clock. The fields are read with the game's bitfield extracts (offset from the
// top << 8 | width).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPhaseStep = 0x06;   // s16 in the match state
constexpr uint32_t kReturnMode = 0x08;  // s16 in the match state: the mode the game comes back from
constexpr uint32_t kStepTimer = 0x18;   // s32 in the match state

constexpr uint32_t kContextDisplay = 36;   // u32 of the match controller: the display record
constexpr uint32_t kContextSetup = 12;     // u32 of the match controller: the match setup record
// Fields of the match setup record.
constexpr uint32_t kSetupTeam = 34;       // u8: the team of the side shown (255: none)
constexpr uint32_t kSetupSide = 35;       // u8: the side shown, 0 or 1 (255: none)
constexpr uint32_t kSetupSideAFlags = 64, kSetupSideBFlags = 100; // u32: 32 while the side is shown

constexpr uint32_t kGoalRecords = 0x0C29E1A0;
constexpr uint32_t kGoalRecordBytes = 120;
constexpr uint32_t kViewedGoal = 0x0C29E16A;        // s8: index of the goal record being viewed
constexpr uint32_t kGoalSides = 12;                 // s16: two bits per side
constexpr uint32_t kGoalTeams = 16;                 // u32: a 6-bit team per side
constexpr uint32_t kGoalClock = 20;                 // u32
constexpr uint32_t kSideABits = 0x0002, kSideBBits = 0x0202;          // offset << 8 | width, of kGoalSides
constexpr uint32_t kSideATeam = 0x0506, kSideBTeam = 0x1506;          // offset << 8 | width, of kGoalTeams
constexpr uint32_t kSidePresent = 1, kSideHighlight = 2;

constexpr uint32_t kHighlight = 0x0C2855CC;         // u32: a shown side is highlighted
constexpr uint32_t kEndRequest = 0x0C25B770;        // u32: set to end the match being shown
constexpr uint32_t kMatchOver = 0x0C2DCEBC;         // u32
constexpr uint32_t kEffectMode = 0x0C2E6506;        // u8: how the effect entries are spread (0 = off)
constexpr uint8_t kEffectsOn = 3;
constexpr uint8_t kNoTeam = 255, kNoSide = 255;

constexpr uint32_t kReleaseGroup = 0x0C0EC45C;      // asset_group_release_all(group)
constexpr uint32_t kResetBanners = 0x0C09A9AA;      // hud_reset_banners(), on the context
constexpr uint32_t kClearSpriteFlags = 0x0C122CC0;  // sprite_layer_clear_flags_all()
constexpr uint32_t kMatchSetup = 0x0C096F1C;        // match_setup(), on the context
constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(phase), on the context

uint32_t setup_record(ContextPointer context) { return load<uint32_t>(context.address + kContextSetup); }

// The goal record being viewed (the index is read again each time, as the original does).
uint32_t viewed_goal() {
    return kGoalRecords + static_cast<uint32_t>(load<int8_t>(kViewedGoal) * static_cast<int32_t>(kGoalRecordBytes));
}

uint32_t side_bits(uint32_t packed) { return bitfield_extract_s16(viewed_goal() + kGoalSides, packed); }

// Clears the shown side and team of the setup record.
void clear_setup_sides(ContextPointer context) {
    store<uint8_t>(setup_record(context) + kSetupSide, kNoSide);
    store<uint8_t>(setup_record(context) + kSetupTeam, kNoTeam);
}

// Shows a present side: the side and its team in the setup record (side 1, when present, replaces side 0), and
// the highlight flag.
void take_side(ContextPointer context, uint8_t side, uint32_t sideBits, uint32_t teamBits) {
    store<uint8_t>(setup_record(context) + kSetupSide, side);
    {
        // The original keeps the team's destination pushed on the stack while it extracts the team.
        const PushedWords destination{setup_record(context) + kSetupTeam};
        const uint32_t team = bitfield_extract_u32(viewed_goal() + kGoalTeams, teamBits);
        store<uint8_t>(load<uint32_t>(destination[0]), static_cast<uint8_t>(team));
    }
    if (side_bits(sideBits) & kSideHighlight) store<uint32_t>(kHighlight, 1);
}

// A present side's clock display: flag 32 in the setup record, the highlight, the goal's clock on the display
// record and the display's state step; the effect entries are then spread.
void show_side(ContextPointer context, uint32_t flagsField, uint32_t sideBits) {
    constexpr uint32_t kApplyClock = 0x0C09311C;   // hud_display_apply_clock(display, clock)
    constexpr uint32_t kDisplayStep = 0x0C093C18;  // hud_display_state_step(display)
    constexpr uint32_t kShownFlags = 32;
    store<uint32_t>(setup_record(context) + flagsField, kShownFlags);
    if (side_bits(sideBits) & kSideHighlight) store<uint32_t>(kHighlight, 1);
    call_game(kApplyClock, load<uint32_t>(context.address + kContextDisplay),
              load<uint32_t>(viewed_goal() + kGoalClock));
    call_game(kDisplayStep, load<uint32_t>(context.address + kContextDisplay));
    store<uint8_t>(kEffectMode, kEffectsOn);
}

}  // namespace

// Step 2. The card screen reports 1 when a goal was picked: the scene is cleared and set up for the goal record
// (present sides, their teams and highlights, the match setup, then each present side's clock display, each
// followed by the effect table refresh); 2 while its replay plays: the match runs (match_dispatch_state) and,
// when it ends (end request or match over), the goal's playback starts again; 3 when the player leaves: the match
// is undone, the scene cleared and the phase steps on to step 3.
void saved_goals_screen_step(ContextPointer context) {
    constexpr uint32_t kCardScreenStep = 0x0C1218F0;     // vmu_saved_goals_screen_step(): 0..3
    constexpr uint32_t kRefreshEffects = 0x0C090F50;     // effect_table_refresh()
    constexpr uint32_t kDispatchState = 0x0C0975EC;      // match_dispatch_state(), on the context
    constexpr uint32_t kStartPlayback = 0x0C0D0038;      // replay_start_goal_playback(mode, index, start)
    constexpr uint32_t kUndoSetup = 0x0C097610;          // match_undo_setup(), on the context
    constexpr uint32_t kInitSlotRecords = 0x0C0ABC1E;    // match_init_both_slot_records()
    constexpr uint32_t kResetVars = 0x0C11904C;          // match_reset_vars(clear)
    constexpr uint32_t kStadium = 0x0C2DCEB8;            // u32: the stadium, index into 0C165254
    constexpr uint32_t kStadiumGroups = 0x0C165254;      // u32 per stadium: its asset group
    constexpr uint32_t kLoadedLanguage = 0x0C349F2A;     // u8: index into 0C1A191C
    constexpr uint32_t kLanguageGroups = 0x0C1A191C;     // u8 per language: its asset group
    constexpr uint32_t kGoalPicked = 1, kReplaying = 2, kLeaving = 3;
    constexpr uint32_t kPlaybackMode = 1;

    enum class Then { Return, RefreshEffects, StartPlayback } then = Then::Return;
    {
        SavedMacl savedMacl;    // the original saves MACL around its record index products (restored before its
        GuestFrame frame(32);   // tail calls); saved r8..r13, pr and MACL
        const uint32_t report = call_game<uint32_t>(kCardScreenStep);
        if (report == kGoalPicked) {
            call_game(kClearSpriteFlags);
            call_game(kReleaseGroup, load<uint32_t>(kStadiumGroups + 4 * load<uint32_t>(kStadium)));
            call_game(kResetBanners);
            store<uint32_t>(kEndRequest, 0);
            clear_setup_sides(context);
            store<uint32_t>(kHighlight, 0);
            store<uint32_t>(setup_record(context) + kSetupSideAFlags, 0);
            store<uint32_t>(setup_record(context) + kSetupSideBFlags, 0);
            store<uint8_t>(kEffectMode, 0);
            if (side_bits(kSideABits) & kSidePresent) take_side(context, 0, kSideABits, kSideATeam);
            if (side_bits(kSideBBits) & kSidePresent) take_side(context, 1, kSideBBits, kSideBTeam);
            call_game(kMatchSetup);
            if (side_bits(kSideABits) & kSidePresent) {
                show_side(context, kSetupSideAFlags, kSideABits);
                call_game(kRefreshEffects);
            }
            if (side_bits(kSideBBits) & kSidePresent) {
                show_side(context, kSetupSideBFlags, kSideBBits);
                then = Then::RefreshEffects;
            }
        } else if (report == kReplaying) {
            if (load<uint8_t>(setup_record(context) + kSetupSide) != kNoSide) {
                store<uint8_t>(kEffectMode, kEffectsOn);
            }
            call_game(kDispatchState);
            if (load<uint32_t>(kEndRequest) != 0 || load<uint32_t>(kMatchOver) != 0) {
                store<uint32_t>(kEndRequest, 0);
                then = Then::StartPlayback;
            }
        } else if (report == kLeaving) {
            call_game(kMatchSetup);
            call_game(kUndoSetup);
            call_game(kResetBanners);
            store<uint32_t>(kEndRequest, 0);
            call_game(kInitSlotRecords);
            call_game(kClearSpriteFlags);
            call_game(kReleaseGroup,
                      static_cast<uint32_t>(load<uint8_t>(kLanguageGroups + load<uint8_t>(kLoadedLanguage))));
            const uint32_t state = MatchContext(context).match_state();
            store<int16_t>(state + kPhaseStep, static_cast<int16_t>(load<int16_t>(state + kPhaseStep) + 1));
            call_game(kResetVars, 0u);
            clear_setup_sides(context);
            store<uint32_t>(setup_record(context) + kSetupSideAFlags, 0);
            store<uint32_t>(setup_record(context) + kSetupSideBFlags, 0);
            store<uint8_t>(kEffectMode, 0);
            store<uint32_t>(kHighlight, 0);
        }
    }
    if (then == Then::RefreshEffects) {
        tail_call_game(kRefreshEffects);
    } else if (then == Then::StartPlayback) {
        tail_call_game(kStartPlayback, kPlaybackMode,
                       static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kViewedGoal))), 0u);
    }
}

// Step 3: reloads the asset slots of entry 25, clears the step's timer and goes back to the mode selection
// (phase 7) with 9 as the mode it comes back from.
void saved_goals_leave(ContextPointer context) {
    constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;   // asset_slot_update(entry)
    constexpr uint32_t kAssetEntry = 25;
    constexpr uint32_t kModeSelectPhase = 7;
    constexpr int16_t kSavedGoalsMode = 9;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kAssetSlotUpdate, kAssetEntry);
        store<int32_t>(MatchContext(context).match_state() + kStepTimer, 0);
        call_game(kSetPhase, context, kModeSelectPhase);
    }
    store<int16_t>(MatchContext(context).match_state() + kReturnMode, kSavedGoalsMode);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A7FEC, scene_saved_goals_screen_step, game::match::saved_goals_screen_step)
VS2_GAME_FUNCTION(0x0C0A8318, scene_saved_goals_leave, game::match::saved_goals_leave)
