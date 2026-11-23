// A preset action attempt of the per-player AI dispatcher (ai_player_attempt_dispatcher), of the same family as the attempts in
// motion/action_attempts.cpp: `player` (r4) and `other` (r5) are the two records the dispatcher hands to every
// check. When `other` is in the right state, the preset action word at 0C12BAEA is copied field by field and applied
// through ai_pipeline_apply_action with the preset record at 0C12BE14.
#include "abi.h"
#include "guest.h"
#include "player/action_word.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kApplyAction =
    0x0C061078;  // ai_pipeline_apply_action(player, other, record, action) + four pushed words
constexpr uint32_t kTestFlags = 0x0C0E4C66;  // player_test_flags_0x18(record): 1 when bit 10 is set without 11

constexpr uint32_t kPresetRecord = 0x0C12BE14;
constexpr uint32_t kPresetWord = 0x0C12BAEA;

// Fields of `other`.
constexpr uint32_t kOtherFlags = 83;  // byte: bit 7 must be set
constexpr uint32_t kOtherActionIndex = 68;  // s16: action in progress
constexpr int16_t kRequiredAction = 479;

// Match context.
constexpr uint32_t kContextMatch = 52;  // word: match record
constexpr uint32_t kMatchFlags = 44;  // word: its two low bits must be clear

}  // namespace

// ai_apply_preset_after_action_479: when `other` has flag bit 7 at +83, player_test_flags_0x18 holds for it, its action in progress is
// 479 and the match record's word +44 has its two low bits clear, applies the preset action (pushed words 1, 0, 0, 1)
// and returns the apply step's result byte; otherwise returns 0.
uint32_t apply_preset_after_action_479(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint8_t kFlagBit = 0x80;
    constexpr uint32_t kMatchFlagMask = 0x3;
    constexpr uint32_t kPlayerWord = 0, kAction = 4;
    GuestFrame frame(16);  // saved register, return address, the player word and the action word
    store<uint32_t>(frame[kPlayerWord], player);
    if ((load<uint8_t>(other + kOtherFlags) & kFlagBit) == 0) return 0;
    if (call_game<int32_t>(kTestFlags, other) != 1) return 0;
    if (load<int16_t>(other + kOtherActionIndex) != kRequiredAction) return 0;
    if ((load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + kMatchFlags) & kMatchFlagMask) != 0) {
        return 0;
    }
    const uint32_t action = frame[kAction];
    copy_action_word(action, kPresetWord);
    const PushedWords pushed{1u, 0u, 0u, 1u};
    return call_game<uint8_t>(kApplyAction, load<uint32_t>(frame[kPlayerWord]), other, kPresetRecord, action);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C060FC2, ai_apply_preset_after_action_479, game::player::apply_preset_after_action_479)
