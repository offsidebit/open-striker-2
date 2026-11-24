// Steps 0 and 1 of game phase 0 (start-up; handler table 0C135158, scene_startup_step_dispatch): the memory card
// check, then the language pack. Both run on the match controller (the game's "current object"): its state record
// (+0x34) holds the step within the phase (s16 at +6) and the step's timer (word at +0x18).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPhaseStep = 0x06;   // s16 in the match state
constexpr uint32_t kStepTimer = 0x18;   // s32 in the match state

constexpr uint32_t kSavedStep = 0x0C25B764;      // u8: the step the next screen returns to
constexpr uint32_t kLanguage = 0x0C2DB4B4;       // s8: the settings record's language
constexpr uint32_t kLoadedLanguage = 0x0C349F2A; // u8: the language the card screens' layout and assets are for
constexpr uint32_t kLanguageGroups = 0x0C1A191C; // u8 per language: its asset group
constexpr uint32_t kLanguagePacks = 0x0C1A08F4;  // u32 per language: its entry of asset group 46

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

// The asset group of the loaded language (the original reads the byte back after storing it).
uint32_t loaded_language_group() { return load<uint8_t>(kLanguageGroups + load<uint8_t>(kLoadedLanguage)); }

}  // namespace

// Step 0: opens the memory card screen - a 600-frame timer, the step saved to 0C25B764 and advanced, the
// screen's curtain timer at 20 (down) and its choice at 1 (curtain lifting), the settings' language noted as the
// loaded one - and continues into asset_slot_update for that language's asset group.
void startup_begin_card_check(ContextPointer context) {
    constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;   // asset_slot_update(group)
    constexpr uint32_t kCurtainTimer = 0x0C349F1E;   // u8: 0 (clear) .. 20 (curtain down)
    constexpr uint32_t kChoice = 0x0C349F1F;         // u8: 0 none, 1 curtain lifting, 2.. a pending request
    constexpr uint8_t kCurtainDown = 20, kCurtainLifting = 1;
    constexpr int32_t kCheckFrames = 600;
    store<int32_t>(match_state(context) + kStepTimer, kCheckFrames);
    store<uint8_t>(kSavedStep, static_cast<uint8_t>(load<int16_t>(match_state(context) + kPhaseStep)));
    const uint32_t state = match_state(context);
    store<int16_t>(state + kPhaseStep, static_cast<int16_t>(load<int16_t>(state + kPhaseStep) + 1));
    store<uint8_t>(kCurtainTimer, kCurtainDown);
    store<uint8_t>(kChoice, kCurtainLifting);
    store<int8_t>(kLoadedLanguage, load<int8_t>(kLanguage));
    tail_call_game(kAssetSlotUpdate, loaded_language_group());
}

// Step 1: runs the memory card screen (vmu_screen_step) and, once it reports 3 (done), leaves the phase: when the
// step's timer is set, releases the loaded language's asset group and - if the settings now name another language
// - its pack entry (group 46) and loads the new language pack; then clears the sprite flags, runs the fade hook,
// sets phase 1 with a 120-frame timer and continues into match_reset_vars(0). Any other report leaves the step
// as it is; the result is the screen's report, or match_reset_vars'.
uint32_t startup_card_screen_step(ContextPointer context) {
    constexpr uint32_t kCardScreenStep = 0x0C11E2D6;    // vmu_screen_step(): 0..3
    constexpr uint32_t kReleaseGroup = 0x0C0EC45C;      // asset_group_release_all(group)
    constexpr uint32_t kReleaseEntry = 0x0C0EC5A4;      // asset_group_release_entry(group, entry)
    constexpr uint32_t kLoadLanguagePack = 0x0C0ED594;  // asset_load_lang_pack()
    constexpr uint32_t kClearSpriteFlags = 0x0C0E9070;  // sprite_layer_clear_flags_all_thunk()
    constexpr uint32_t kFadeHook = 0x0C116C44;          // scene_fade_hook_noop(a, b, c): an empty stub
    constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(phase), on the context
    constexpr uint32_t kResetVars = 0x0C11904C;         // match_reset_vars(clear)
    constexpr uint32_t kLanguagePackGroup = 46;
    constexpr uint32_t kFadeA = 12288, kFadeB = 768;
    constexpr uint32_t kCardScreenDone = 3;
    constexpr uint32_t kNextPhase = 1;
    constexpr int32_t kNextTimer = 120;
    {
        GuestFrame frame(8);   // saved r13 and pr
        const uint32_t report = call_game<uint32_t>(kCardScreenStep);
        if (report != kCardScreenDone) return report;

        if (load<int32_t>(match_state(context) + kStepTimer) != 0) {
            store<int32_t>(match_state(context) + kStepTimer, 1);
            call_game(kReleaseGroup, loaded_language_group());
            if (load<int8_t>(kLoadedLanguage) != load<int8_t>(kLanguage)) {
                call_game(kReleaseEntry, kLanguagePackGroup,
                          load<uint32_t>(kLanguagePacks + 4 * load<uint8_t>(kLoadedLanguage)));
                call_game(kLoadLanguagePack);
            }
        }
        call_game(kClearSpriteFlags);
        call_game(kFadeHook, kFadeA, kFadeB, 0u);
        call_game(kSetPhase, context, kNextPhase);
        store<int32_t>(match_state(context) + kStepTimer, kNextTimer);
    }
    return tail_call_game<uint32_t>(kResetVars, 0u);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A4E18, scene_startup_begin_card_check, game::match::startup_begin_card_check)
VS2_GAME_FUNCTION(0x0C0A4E52, scene_startup_card_screen_step, game::match::startup_card_screen_step)
