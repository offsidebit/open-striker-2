// The end-of-match check of the sudden-death period ("V GOAL" / "G GOAL").
//
// In the match scene (the match state's halfword +4 is 3), the match record's byte +9 walks through three phases:
// 0 - wait for the banner countdown (+48), then show the golden-goal banner; 1 - when the period countdown (+52)
// has run out, end the match if the sides' scores differ, or, depending on the mode settings, either end it or
// announce sudden death (V GOAL or G GOAL by the first settings byte); 2 - end the match when the last countdown
// (+56) has run out, unless the mode setting is 4.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kShowGoldenBanner = 0x0C0E9A34;  // hud_show_golden_banner()
constexpr uint32_t kShowVGoalText = 0x0C0E9A62;     // hud_show_vgoal_text()
constexpr uint32_t kShowGGoalText = 0x0C0E9A90;     // hud_show_ggoal_text()
constexpr uint32_t kModeSettingC = 0x0C1131AE;      // match_mode_setting_column2() -> byte
constexpr uint32_t kModeAllowedBits = 0x0C113202;   // player_mode_allowed_bits(bits) -> non-zero when allowed
constexpr uint32_t kPlaySoundB = 0x0C116052;        // snd_play_se_command_3(id)

constexpr uint32_t kPaused = 0x0C2D82B0;            // s16: non-zero while the game is paused
constexpr uint32_t kSettings = 0x0C2DB4B4;          // settings record; s8 +0: zero announces V GOAL
constexpr uint32_t kSettingTable = 0x0C17B66C;      // word per mode setting value
constexpr uint32_t kSettingGate = 0x0C25B77C;       // word: zero ends the match when the setting's entry is set

constexpr uint32_t kContextMatch = 12;   // context word: the match record
constexpr uint32_t kContextState = 52;   // context word: the match state record

// Match record.
constexpr uint32_t kPhase = 9;                      // s8 / u8: 0, 1, 2 as above
constexpr uint32_t kFirstSide = 36, kSideSize = 36; // side records
constexpr uint32_t kSideScore = 14;                 // s8 in a side record

// Match state record.
constexpr uint32_t kScene = 4;            // s16
constexpr uint32_t kModeBits = 8;         // s16
constexpr uint32_t kBannerCountdown = 48; // s32
constexpr uint32_t kPeriodCountdown = 52; // s32, clamped at zero
constexpr uint32_t kFinalCountdown = 56;  // s32, clamped at zero
constexpr uint32_t kModeOverride = 84;    // word

constexpr int16_t kSceneMatch = 3;
constexpr uint8_t kPhaseBanner = 0, kPhasePlaying = 1, kPhaseDecided = 2;
constexpr uint32_t kAllowedBit = 1;
constexpr uint8_t kSettingNoFinalEnd = 4;
constexpr int32_t kVGoalSound = 92, kGGoalSound = 115;

uint32_t state_record(ContextPointer context) { return load<uint32_t>(context.address + kContextState); }
uint32_t match_record(ContextPointer context) { return load<uint32_t>(context.address + kContextMatch); }

// Decrements a countdown of the match state record and clamps it at zero, re-reading the record pointer each time
// as the original does.
void count_down(ContextPointer context, uint32_t field) {
    const uint32_t state = state_record(context);
    store<int32_t>(state + field, load<int32_t>(state + field) - 1);
    if (load<int32_t>(state_record(context) + field) < 0) store<int32_t>(state_record(context) + field, 0);
}

uint8_t mode_setting_c() { return static_cast<uint8_t>(call_game<uint32_t>(kModeSettingC)); }

}  // namespace

// match_check_golden_goal @0C0C7CC0: 1 when the match ends now, else 0. While paused it changes nothing and returns
// its caller's r0 untouched, so the rewrite hands back the value the register held on entry.
uint32_t check_golden_goal(ContextPointer context) {
    const uint32_t entryResult = g_cpu.r[0];   // returned unchanged while paused
    GuestFrame frame(12);   // pr and two local words
    if (load<int16_t>(kPaused) != 0) return entryResult;
    if (load<int16_t>(state_record(context) + kScene) != kSceneMatch) return 0;

    if (load<int8_t>(match_record(context) + kPhase) == kPhaseBanner) {
        const uint32_t state = state_record(context);
        const int32_t countdown = load<int32_t>(state + kBannerCountdown);
        store<int32_t>(state + kBannerCountdown, countdown - 1);
        if (countdown != 0) return 0;
        call_game(kShowGoldenBanner);
        store<uint8_t>(match_record(context) + kPhase, kPhasePlaying);
        return 0;
    }

    if (load<uint8_t>(match_record(context) + kPhase) == kPhasePlaying) {
        count_down(context, kPeriodCountdown);
        if (load<int32_t>(state_record(context) + kPeriodCountdown) > 0) return 0;

        // The original keeps the match record and its first side record in its frame here.
        const uint32_t match = match_record(context);
        const uint32_t firstSide = match + kFirstSide;
        store<uint32_t>(frame[0], match);
        store<uint32_t>(frame[4], firstSide);
        if (load<int8_t>(firstSide + kSideScore) != load<int8_t>(firstSide + kSideSize + kSideScore)) return 1;

        if (load<uint32_t>(state_record(context) + kModeOverride) == 0 &&
            call_game<uint32_t>(kModeAllowedBits, kAllowedBit) != 0 &&
            load<int16_t>(state_record(context) + kModeBits) != 0) {
            return 1;
        }
        if (mode_setting_c() == 0) return 1;
        if (call_game<uint32_t>(kModeAllowedBits, kAllowedBit) != 0) {
            const uint8_t setting = mode_setting_c();
            if (load<uint32_t>(kSettingTable + 4 * setting) != 0 && load<uint32_t>(kSettingGate) == 0) return 1;
        }
        if (load<int8_t>(kSettings) == 0) {
            call_game(kShowVGoalText);
            call_game(kPlaySoundB, kVGoalSound);
        } else {
            call_game(kShowGGoalText);
            call_game(kPlaySoundB, kGGoalSound);
        }
        store<uint8_t>(match_record(context) + kPhase, kPhaseDecided);
        return 0;
    }

    count_down(context, kFinalCountdown);
    if (mode_setting_c() == kSettingNoFinalEnd) return 0;
    if (load<int32_t>(state_record(context) + kFinalCountdown) > 0) return 0;
    return 1;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C7CC0, match_check_golden_goal, game::match::check_golden_goal)
