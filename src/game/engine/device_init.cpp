// Start-up of the controller ports and the saved-configuration defaults.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "match/functions.h"
#include "menu/menu_state.h"
#include "save/functions.h"
#include "save/settings_record.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kSelectedLanguage = 0x0C349F2A; // byte: index into the pack table
constexpr uint32_t kPackTable = 0x0C1A08F4;        // words indexed by the language byte
constexpr uint32_t kFlagA = 0x0C1A08A8;            // bytes cleared before the language pack load
constexpr uint32_t kFlagB = 0x0C1A08A9;

constexpr uint32_t kDefaultState = 2047;           // port state word value that selects the first layout
constexpr uint32_t kMaskArg1 = 4;
constexpr uint32_t kMaskArg2 = 1024;
constexpr uint32_t kMaskArg3LayoutA = 512;          // the last two arguments depend on the layout
constexpr uint32_t kMaskArg3LayoutB = 2;
constexpr uint32_t kMaskArg4LayoutA = 256;
constexpr uint32_t kMaskArg4LayoutB = 512;

constexpr uint32_t kLayoutEntries = 6;             // the mode settings rows of the saved settings
constexpr uint8_t kLayoutFlagByte = 32;
constexpr uint8_t kLayoutExtraBits = 7;
constexpr uint8_t kLayoutValueDefault = 1;
constexpr uint8_t kLayoutValueSpecial = 5;
constexpr uint32_t kLayoutSpecialIndex = 4;
constexpr uint8_t kLayoutFourth = 4;
constexpr uint8_t kStickDefault = 127;             // the three volumes

constexpr uint32_t kGroupLanguage = 46;

// The mapping from the stored language value to the save block's first byte (value 5 and unknown values leave
// the byte as it was).
void store_language_byte(uint32_t language) {
    save::SettingsRecord& settings = save::settings();
    switch (language) {
        case 0: settings.language = 0; break;
        case 1: settings.language = 1; break;
        case 2: settings.language = 3; break;
        case 3: settings.language = 2; break;
        case 4: settings.language = 4; break;
        default: break;
    }
}

// Reports the controller layout of port `port` to the mask handler.
void apply_masks(uint32_t port, bool default_layout) {
    call::util_store_row_shifted4(port, kMaskArg1, kMaskArg2, default_layout ? kMaskArg3LayoutA : kMaskArg3LayoutB,
                                  default_layout ? kMaskArg4LayoutA : kMaskArg4LayoutB);
}

}  // namespace

// Initialises the pad layout for both ports from the first port's state, writes the default save-block
// assignments, chooses the first save byte from the stored language, then releases the language group entry
// and loads the language pack, then runs the closing step.
void init_devices() {
    const uint32_t first_state = call::pad_port_get(0u);
    call::pad_port_get(1u);
    apply_masks(0, load<uint32_t>(first_state) == kDefaultState);
    apply_masks(1, load<uint32_t>(first_state) == kDefaultState);

    save::SettingsRecord& settings = save::settings();
    settings.language = 1;
    settings.unknown1 |= 1;
    call::save_init_slot_entry(0u);
    call::save_init_slot_entry(1u);
    settings.level = 1;
    settings.clockMode = 2;
    settings.unlockFlags = 0;
    settings.unlockPoints = 0;
    for (uint32_t i = 0; i < kLayoutEntries; ++i) {
        save::ModeSettings& entry = settings.modeSettings[i];
        entry.settingB = 0;
        entry.settingC = i == kLayoutSpecialIndex ? kLayoutValueSpecial : kLayoutValueDefault;
        entry.settingA = kLayoutFourth;
        entry.flags = kLayoutFlagByte;
        if (i != 0 && i != kLayoutSpecialIndex) entry.flags |= kLayoutExtraBits;
    }
    settings.mode6SettingA = kLayoutFourth;
    settings.musicVolume = kStickDefault;
    settings.effectVolume = kStickDefault;
    settings.voiceVolume = kStickDefault;
    menu::state().musicEntry = 0;
    menu::state().effectEntry = 0;
    menu::state().voiceEntry = 0;

    int32_t language = 0;
    call::option_read_language(language);
    store_language_byte(static_cast<uint32_t>(language));

    store<uint8_t>(kFlagA, 0);
    store<uint8_t>(kFlagB, 0);
    const uint32_t pack = load<uint32_t>(kPackTable + 4 * load<uint8_t>(kSelectedLanguage));
    call::asset_group_release_entry(kGroupLanguage, pack);
    static_cast<uint32_t>(call::asset_load_lang_pack());
    call::save_pack_settings_record();
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10DA58, game_init_devices, game::engine::init_devices)
