// Game phase 9, the save menu, run on the match controller: the dispatcher counts the phase's frames in the match
// state's word +24 and runs the step its s16 at +6 selects from the table at 0C1351D0 - 0 loads the language's
// asset slot, 1 runs the save menu screen (save/save_menu_screen.cpp) until it reports 1, 2 releases the menu's
// assets and reloads the language pack when the language changed, 3.. the fade out to the main menu
// (menu_fade.cpp, main_menu.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPhaseSteps = 0x0C1351D0;    // handler per step
constexpr uint32_t kPhaseFrames = 24;           // u32 of the match state
constexpr uint32_t kPhaseStep = 6;              // s16 of the match state

constexpr uint32_t kSetPhase = 0x0C0A4A48;           // match_set_phase(phase)
constexpr uint32_t kSoundCue12 = 0x0C115F88;         // snd_cue_cmd_12(argument)
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;    // asset_slot_update(group)
constexpr uint32_t kReleaseGroup = 0x0C0EC45C;       // asset_group_release_all(group)
constexpr uint32_t kReleaseEntry = 0x0C0EC5A4;       // asset_group_release_entry(group, entry)
constexpr uint32_t kLoadLanguagePack = 0x0C0ED594;   // asset_load_lang_pack()
constexpr uint32_t kSaveMenuStep = 0x0C112670;       // save_menu_screen_step() -> 1 when the menu closes

constexpr uint32_t kSettingsLanguage = 0x0C2DB4B4;   // s8: the language the settings hold
constexpr uint32_t kLoadedLanguage = 0x0C349F2A;     // s8: the language whose assets are loaded
constexpr uint32_t kLanguageGroups = 0x0C1A191C;     // u8 asset group per language
constexpr uint32_t kLanguageEntries = 0x0C1A08F4;    // u32 entry of asset group 46 per language
constexpr uint32_t kLanguageEntryGroup = 46;
constexpr uint32_t kTimerByte = 0x0C349F1E, kFlagByte = 0x0C349F1F;

uint32_t language_group(uint32_t language) { return load<uint8_t>(kLanguageGroups + language); }

}  // namespace

// scene_phase_9_step_dispatch @0C0A7780: counts the phase frame and continues (a tail call) into the step's handler.
void save_menu_phase_dispatch(ContextPointer context) {
    const uint32_t frames = MatchContext(context).match_state() + kPhaseFrames;
    store<uint32_t>(frames, load<uint32_t>(frames) + 1);
    const int32_t step = load<int16_t>(MatchContext(context).match_state() + kPhaseStep);
    tail_call_game(load<uint32_t>(kPhaseSteps + 4 * static_cast<uint32_t>(step)));
}

// scene_asset_slot_refresh_step @0C0A77D8 (step 0): takes the settings' language as the loaded one and updates its
// asset slot, then goes to step 1 with the bytes 0C349F1F / 0C349F1E set to 1 and 20.
void save_menu_load_language(ContextPointer context) {
    {
        const GuestFrame frame(4);   // the saved return address
        store<uint8_t>(kLoadedLanguage, load<uint8_t>(kSettingsLanguage));
        call_game(kAssetSlotUpdate, language_group(load<uint8_t>(kLoadedLanguage)));
    }
    store<int16_t>(MatchContext(context).match_state() + kPhaseStep, 1);
    store<uint8_t>(kFlagByte, 1);
    store<uint8_t>(kTimerByte, 20);
}

// scene_phase_9_poll_done @0C0A7804 (step 1): runs the save menu screen; when it returns 1, goes to step 2.
// Returns what the original leaves in r0 (the screen's result, 2 after the switch).
int32_t save_menu_poll(ContextPointer context) {
    constexpr int16_t kReleaseStep = 2;
    const GuestFrame frame(4);   // the saved return address
    const int32_t result = call_game<int32_t>(kSaveMenuStep);
    if (result != 1) return result;
    store<int16_t>(MatchContext(context).match_state() + kPhaseStep, kReleaseStep);
    return kReleaseStep;
}

// scene_release_assets_load_lang @0C0A781C (step 2): sets match phase 9, cues sound command 12 (64) and releases
// the loaded language's asset group; when the settings now hold another language, releases its entry of asset
// group 46 and reloads the language pack (a tail call).
void save_menu_release_assets(ContextPointer context) {
    constexpr uint32_t kSaveMenuPhase = 9, kCueArgument = 64;
    (void)context;   // match_set_phase reads it from r14
    {
        const GuestFrame frame(8);   // r13 and pr
        call_game(kSetPhase, kSaveMenuPhase);
        call_game(kSoundCue12, kCueArgument);
        call_game(kReleaseGroup, language_group(load<uint8_t>(kLoadedLanguage)));
        if (load<int8_t>(kLoadedLanguage) == load<int8_t>(kSettingsLanguage)) return;
        call_game(kReleaseEntry, kLanguageEntryGroup,
                  load<uint32_t>(kLanguageEntries + 4 * static_cast<uint32_t>(load<uint8_t>(kLoadedLanguage))));
    }
    tail_call_game(kLoadLanguagePack);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A7780, scene_phase_9_step_dispatch, game::match::save_menu_phase_dispatch)
VS2_GAME_FUNCTION(0x0C0A77D8, scene_asset_slot_refresh_step, game::match::save_menu_load_language)
VS2_GAME_FUNCTION(0x0C0A7804, scene_phase_9_poll_done, game::match::save_menu_poll)
VS2_GAME_FUNCTION(0x0C0A781C, scene_release_assets_load_lang, game::match::save_menu_release_assets)
