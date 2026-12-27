// Per-mode settings read from the statistics block (0C2DB4B4, see
// save/save_block.cpp) for the current match mode (s16 +0x08 of the match
// state). Modes without a fixed answer index a 4-byte row of the table at
// +0x15 by mode modulo 6 (game division through floats, as the original's
// math_mod_int).
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "save/settings_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kModeRows = save::kSettingsAddress + offsetof(save::SettingsRecord, modeSettings);   // by mode % 6
constexpr int32_t kModeRowCount = 6;

int16_t match_mode(ContextPointer context) { return load<int16_t>(load<uint32_t>(context.address + 0x34) + 0x08); }

int8_t mode_row_byte(ContextPointer context, uint32_t column) {
    const int32_t row = game_mod(match_mode(context), kModeRowCount);
    return load<int8_t>(kModeRows + sizeof(save::ModeSettings) * static_cast<uint32_t>(row) + column);
}

}  // namespace

// match_mode_setting_column2: byte +0x2B in modes 7 and 8, 0 in mode 1, byte +0x1B in
// mode 12, 5 in mode 4, else column 2 of the mode row.
int32_t mode_setting_c(ContextPointer context) {
    switch (match_mode(context)) {
        case 7:
        case 8: return save::settings().modeSettings[5].settingC;
        case 1: return 0;
        case 12: return save::settings().modeSettings[1].settingC;
        case 4: return 5;
        default: return mode_row_byte(context, 2);
    }
}

// match_mode_setting_column3: in mode 6 byte +0x14 (1 when it is zero), 4 in modes 2 and
// 12, 0 in mode 1, byte +0x2C in modes 7, 8 and 5, else column 3 of the mode
// row.
int32_t mode_setting_a(ContextPointer context) {
    switch (match_mode(context)) {
        case 6: {
            const int8_t value = static_cast<int8_t>(save::settings().mode6SettingA);
            return static_cast<uint8_t>(value) != 0 ? value : 1;
        }
        case 2:
        case 12: return 4;
        case 1: return 0;
        case 7:
        case 8:
        case 5: return save::settings().modeSettings[5].settingA;
        default: return mode_row_byte(context, 3);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C1131AE, match_mode_setting_column2, game::match::mode_setting_c)
VS2_GAME_FUNCTION(0x0C1130EE, match_mode_setting_column3, game::match::mode_setting_a)
