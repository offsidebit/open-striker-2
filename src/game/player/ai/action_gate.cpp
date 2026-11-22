// One step of the per-player AI dispatcher (sub_0c05dc4c): unless a set of match conditions holds the AI back, run
// the action deciders in turn and report whether one of them acted. When it is held back, an AI record left in
// action state 4 (+197) is reset. The record is the player's AI record; `player` is the player record itself
// (side byte +12, control index +14). The context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kChooseAction = 0x0C063790;   // ai_action_decider_first(record, player) -> non-zero when it acted
constexpr uint32_t kActionState4 = 0x0C063DEC;   // ai_attempt_code4_action(record, player) -> non-zero when it acted
constexpr uint32_t kUpdateTargets = 0x0C063F04;  // ai_attempt_kind4_action(record, player) -> non-zero when it acted

constexpr uint32_t kContextWorld = 4;            // word: world record; s8 at +0 is its mode (2 holds the AI back)
constexpr uint32_t kContextMatch = 8;            // word: match record
constexpr uint32_t kContextControls = 76;        // control record per control index
constexpr uint32_t kWorldBall = 14488;           // world: word, a record whose float +12 is the ball height
constexpr uint32_t kBallHeight = 12;
constexpr uint32_t kMatchSide = 204;             // match: word, a side number
constexpr uint32_t kControlMode = 192;           // control: s8, 1 lets the hold-back conditions apply
constexpr uint32_t kControlSide = 776;           // control: word, a side number

constexpr uint32_t kPlayerSide = 12;             // s8
constexpr uint32_t kPlayerControl = 14;          // s8

constexpr uint32_t kRecordDescriptor = 4;        // AI record: word, descriptor with s8 +19 and u8 +24
constexpr uint32_t kRecordMode85 = 85;           // AI record: u8
constexpr uint32_t kRecordActionState = 197;     // AI record: u8
constexpr uint32_t kRecordMode208 = 208;         // AI record: u8

constexpr float kLowBall = 0x1.7FFFFEp+0f;       // 1.49999988 (0x3FBFFFFF)
constexpr int8_t kWorldModeHeld = 2;
constexpr uint8_t kActionState4Value = 4, kMode85Excluded = 4;

}  // namespace

// ai_try_actions @0C0636AC. The AI goes ahead unless the match side differs from the player's, the player's control
// is in mode 1, the ball is below 1.5, the world mode is not 2 and either mode +208 is not 1 or the descriptor's
// +19 is clear and its +24 is 1. Going ahead: when the control's side is the player's own, the three deciders are
// tried in order, otherwise only the first; the result is 1 when a decider acted.
int32_t ai_try_actions(uint32_t record, uint32_t player, ContextPointer context) {
    GuestFrame frame(16);   // three saved registers and the return address
    const uint32_t ctx = context.address;

    const int32_t controlIndex = load<int8_t>(player + kPlayerControl);
    const uint32_t match = load<uint32_t>(ctx + kContextMatch);
    const int32_t playerSide = load<int8_t>(player + kPlayerSide);
    const int32_t matchSide = load<int32_t>(match + kMatchSide);
    const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(controlIndex));

    bool held = true;
    if (matchSide != playerSide && load<int8_t>(control + kControlMode) == 1) {
        const uint32_t ball = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
        if (kLowBall > load<float>(ball + kBallHeight) &&
            load<int8_t>(load<uint32_t>(ctx + kContextWorld)) != kWorldModeHeld) {
            if (load<uint8_t>(record + kRecordMode208) != 1) {
                held = false;
            } else if (load<int8_t>(load<uint32_t>(record + kRecordDescriptor) + 19) == 0) {
                held = load<uint8_t>(load<uint32_t>(record + kRecordDescriptor) + 24) == 1;
            }
        }
    }

    if (held) {
        if (load<uint8_t>(record + kRecordMode85) != kMode85Excluded &&
            load<uint8_t>(record + kRecordActionState) == kActionState4Value) {
            store<uint8_t>(record + kRecordActionState, 0);
        }
        return 0;
    }

    const bool ownSide = load<int32_t>(control + kControlSide) == load<int8_t>(player + kPlayerSide);
    if (call_game<int32_t>(kChooseAction, record, player) != 0) return 1;
    if (!ownSide) return 0;
    if (call_game<int32_t>(kActionState4, record, player) != 0) return 1;
    return call_game<int32_t>(kUpdateTargets, record, player) != 0 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0636AC, ai_try_actions, game::player::ai_try_actions)
