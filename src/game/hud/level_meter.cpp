// A level meter of the HUD, kept in the record at 0C2E6750: two enable words
// (+0, +4), the raw level (+0x0B, a signed byte computed by
// hud_compute_meter_level from the team statistics, which also leaves its two
// terms at +9 and +10) and the shown step (+8, the level mapped through
// the 39-entry byte table at 0C140E54). The meter is drawn centred in an
// 80-unit row: a frame sprite and the step's sprite (s16 frames at
// 0C1931F4) one frame width to its right.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kMeter = 0x0C2E6750;
constexpr uint32_t kEnableA = kMeter + 0x00, kEnableB = kMeter + 0x04;    // words
constexpr uint32_t kStep = kMeter + 0x08;                                 // u8
constexpr uint32_t kLevel = kMeter + 0x0B;                                // s8

constexpr uint32_t kComputeLevel = 0x0C0CD5DE;     // hud_compute_meter_level(match byte +11, match byte +10)
constexpr uint32_t kUpdateLevelMeter = 0x0C0CD810;  // hud_update_level_meter(), below
constexpr uint32_t kMeterAux = 0x0C0CD86A;         // sub_0c0cd86a()
constexpr uint32_t kPlaceMeter = 0x0C0CD96C;       // (x, y, step), through sprite_layer_alloc
constexpr uint32_t kPlaceMeterB = 0x0C0CD9B2;      // (x, y, step), through sub_0c12287c

// The meter's row: 17, or 20 in the match state's mode 9 (s16 at +0x12).
uint32_t meter_row(ContextPointer context) {
    constexpr int16_t kLowRowMode = 9;
    constexpr uint32_t kRow = 17, kLowRowOffset = 3;
    const bool low = HudMatchState(match::MatchContext(context).match_state()).strip_mode() == kLowRowMode;
    return (low ? kLowRowOffset : 0) + kRow;
}

// The x that centres the meter (frame width at 0C1A5AD8, step width at
// 0C1A5ACC) in the 80-unit row, halved towards zero.
uint32_t meter_column() {
    constexpr uint32_t kFrameLayout = 0x0C1A5AD4, kStepLayout = 0x0C1A5AC8;    // layout entries, +4 width
    constexpr int32_t kRowWidth = 80;
    const int32_t free = -static_cast<int32_t>(LayoutEntry(kFrameLayout).width()) - LayoutEntry(kStepLayout).width() +
                         kRowWidth;
    return static_cast<uint32_t>(free / 2);
}

}  // namespace

// hud_update_level_meter: recomputes the meter's level from the match record's bytes
// +11 and +10 and maps it, clamped to 0..38, to the shown step; at match
// byte +11 = 6 a step of 8 is shown as 9.
void update_level_meter(ContextPointer context) {
    constexpr uint32_t kStepTable = 0x0C140E54;    // s8[39]
    constexpr int32_t kLastLevel = 38;
    constexpr uint8_t kSpecialMatchByte = 6, kSpecialStep = 8, kSpecialStepShown = 9;
    GuestFrame frame(12);    // saved r13, pr and a local
    const uint32_t record = match::MatchRecord(context).address();
    const uint32_t level = call_game<uint32_t>(kComputeLevel, static_cast<uint32_t>(load<uint8_t>(record + 11)),
                                               static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + 10))));
    store<uint8_t>(kLevel, static_cast<uint8_t>(level));
    int32_t index = load<int8_t>(kLevel);
    if (index < 0) {
        index = 0;
    } else if (index > kLastLevel) {
        index = kLastLevel;
    }
    store<int8_t>(kStep, load<int8_t>(kStepTable + static_cast<uint32_t>(index)));
    if (load<uint8_t>(match::MatchRecord(context).address() + 11) == kSpecialMatchByte &&
        load<uint8_t>(kStep) == kSpecialStep) {
        store<uint8_t>(kStep, kSpecialStepShown);
    }
}

// hud_refresh_level_meter: while either enable word is set, updates the meter (and
// runs sub_0c0cd86a) and draws it with sprite_layer_alloc.
void refresh_level_meter(ContextPointer context) {
    if (load<uint32_t>(kEnableA) == 0 && load<uint32_t>(kEnableB) == 0) return;
    uint32_t row;
    {
        GuestFrame frame(8);    // saved r13 and pr
        call_game(kUpdateLevelMeter, context);
        call_game(kMeterAux);
        row = meter_row(context);
    }
    tail_call_game(kPlaceMeter, meter_column(), row, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kStep))));
}

// hud_show_level_meter: updates the meter and draws it with the second sprite entry
// point, unconditionally.
void show_level_meter(ContextPointer context) {
    uint32_t row;
    {
        GuestFrame frame(8);    // saved r13 and pr
        call_game(kUpdateLevelMeter, context);
        row = meter_row(context);
    }
    tail_call_game(kPlaceMeterB, meter_column(), row, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kStep))));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CD810, hud_update_level_meter, game::hud::update_level_meter)
VS2_GAME_FUNCTION(0x0C0CD8D8, hud_refresh_level_meter, game::hud::refresh_level_meter)
VS2_GAME_FUNCTION(0x0C0CD92E, hud_show_level_meter, game::hud::show_level_meter)
