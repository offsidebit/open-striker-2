// Per-player AI step and the action variant that follows a successful "cross" evaluation.
//
// Both read the "current object" the caller left in the context register (a ContextPointer here) or pass the game's
// own records on to other game functions; the records are named by offset because their purpose is not established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerEntity = 0x00;         // word: address of the entity record this AI player drives
constexpr uint32_t kPlayerPhase = 0x03;          // byte: set to 2 once an action has been chosen
constexpr uint32_t kPlayerSlotIndex = 0x0C;      // signed byte: index into the context's table of records (+0x64)
constexpr uint32_t kPlayerTargetCopy = 0x08;     // word: receives a value computed by the action
constexpr uint32_t kPlayerSourceWord = 0x1C;     // word copied into +0x08 by the first action branch
constexpr uint32_t kPlayerMode = 0x28;           // word: 1 selects the fixed argument 4
constexpr uint32_t kPlayerActionRecord = 0x41C;  // word: address of the AI action record (1052)
constexpr uint32_t kPlayerActionOwner = 0xD00;   // word: address of the record the action is attached to (3328)
constexpr uint32_t kContextSlotTable = 0x64;     // in the context: words indexed by the player's slot index
constexpr uint32_t kActionMarkerOffset = 1;      // byte in the action record that run_ai_step stamps

constexpr uint32_t kSlotsCheckFunction = 0x0C07EC8C;      // returns non-zero when the step must stop here
constexpr uint32_t kActionDoneFunction = 0x0C07F052;      // (record, entity): non-zero when the action is done
constexpr uint32_t kPathAFunction = 0x0C07C678;           // (entity)
constexpr uint32_t kMapAnimCodeFunction = 0x0C07E502;     // (action record, entity)
constexpr uint32_t kPathBFunction = 0x0C07C804;           // (action record, entity)
constexpr uint32_t kPathCFunction = 0x0C07D9D0;           // (action record, entity)
constexpr uint32_t kFinalStepFunction = 0x0C07EF28;       // (action record, entity), tail-called

constexpr uint32_t kCrossFunction = 0x0C07D0E8;           // ai_evaluate_cross_action: cross / long pass evaluation
constexpr uint32_t kStateFiveCheckFunction = 0x0C07E85E;  // (player, owner)
constexpr uint32_t kDirectionSignFunction = 0x0C07EE72;   // (player, owner)
constexpr uint32_t kSlotRefreshFunction = 0x0C0E7654;     // (record, value)

constexpr uint32_t kWindowFunction = 0x0C0E4C8A;     // (owner, side, entity, f4, f5, f6): non-zero when inside
constexpr uint32_t kPositionFunction = 0x0C07E58C;   // (owner, f4): non-zero when the position test passes
constexpr uint32_t kStatusFunction = 0x0C07DB6C;     // (player, owner, status byte address): low byte 5 = none
constexpr uint32_t kFindFunction = 0x0C07E10E;       // (player, owner): low byte 5 = none
constexpr uint32_t kApplyFunction = 0x0C07DD00;      // (player, owner, value, flag): non-zero on success
constexpr uint32_t kNoResult = 5;                    // low byte the status functions return for "nothing found"
constexpr uint32_t kStatusLocal = 0;                 // offset of the status byte in the caller's frame

}  // namespace

// Finishes an action once its phase is chosen: stamps the phase, then either keeps the word at +0x1C as the player's
// value (when the state-5 check passes; the slot table is refreshed first) or refreshes the slot table and takes the
// direction sign instead. Always returns 1. Runs inside the caller's frame, so the calls see the original's depth.
static int32_t commit_action(uint32_t player, uint32_t owner, uint32_t ownerRecord, uint32_t phase) {
    store<uint8_t>(player + kPlayerPhase, static_cast<uint8_t>(phase));
    if (call_game<int32_t>(kStateFiveCheckFunction, player, owner) != 0) {
        const int32_t argument = load<int32_t>(player + kPlayerMode) == 1 ? 4 : load<int8_t>(player);
        call_game<void>(kSlotRefreshFunction, ownerRecord, argument);
        store<uint32_t>(player + kPlayerTargetCopy, load<uint32_t>(player + kPlayerSourceWord));
    } else {
        call_game<void>(kSlotRefreshFunction, ownerRecord, 0);
        const int32_t sign = call_game<int32_t>(kDirectionSignFunction, player, owner);
        store<uint32_t>(player + kPlayerTargetCopy, static_cast<uint32_t>(sign));
    }
    return 1;
}

// Shared tail of the two window variants: status, lookup, then the apply call (phase 3 with the lookup's value, or
// phase 2 with `fallback` when the lookup found nothing). Returns the phase, or 0 when the action does not apply.
static uint32_t choose_phase(uint32_t player, uint32_t owner, uint32_t statusAddress, bool fallbackFromStatus) {
    if ((call_game<uint32_t>(kStatusFunction, player, owner, statusAddress) & 0xFF) == kNoResult) return 0;
    const uint32_t found = call_game<uint32_t>(kFindFunction, player, owner);
    if ((found & 0xFF) == kNoResult) {
        const uint32_t fallback = fallbackFromStatus ? static_cast<uint32_t>(load<int8_t>(statusAddress)) : 0;
        return call_game<uint32_t>(kApplyFunction, player, owner, fallback, 0u) == 0 ? 0 : 2;
    }
    return call_game<uint32_t>(kApplyFunction, player, owner, found, 1u) == 0 ? 0 : 3;
}

// Runs the cross evaluation; when it succeeds, commits phase 2. Returns 1 when it did, else 0.
int32_t action_after_cross(uint32_t player, uint32_t owner) {
    GuestFrame frame(20);  // four saved registers and the return address
    const uint32_t ownerRecord = load<uint32_t>(owner + kPlayerActionOwner);  // read before the call (delay slot)
    if (call_game<int32_t>(kCrossFunction, player, owner) == 0) return 0;
    return commit_action(player, owner, ownerRecord, 2);
}

// Action variant that scales the player's byte at +1 into position windows and tests the owner against them with
// two checks; either passing is enough. Then the shared decision picks phase 2 or 3. Returns 1 when an action was
// started, else 0.
int32_t action_window_a(uint32_t player, uint32_t owner) {
    constexpr float kScale = 4.0f;
    constexpr float kHighOffset = 8.0f;
    constexpr float kSlopeScale = 0x1.333332p+0f;   // game value 1.19999993
    constexpr float kSlopeOffset = 0x1.333332p+2f;  // game value 4.79999971
    GuestFrame frame(40);  // eight saved registers (four of them floats), return address and one local word
    const uint32_t ownerRecord = load<uint32_t>(owner + kPlayerActionOwner);
    store<uint8_t>(frame[kStatusLocal], 0);
    const float count = static_cast<float>(load<uint8_t>(player + 1));
    const float zero = 0.0f;
    const float low = (count * zero) / kScale + zero;
    const float high = low + kHighOffset;
    const float slope = -(count * kSlopeScale) / kScale + kSlopeOffset;

    const int32_t side = load<int8_t>(owner + 15);
    const uint32_t entity = load<uint32_t>(player + 12);
    if (call_game<int32_t>(kWindowFunction, owner, side, entity, zero, high, slope) == 0) {
        if (call_game<int32_t>(kPositionFunction, owner, low) == 0) return 0;
    }
    const uint32_t phase = choose_phase(player, owner, frame[kStatusLocal], false);
    if (phase == 0) return 0;
    return commit_action(player, owner, ownerRecord, phase);
}

// Second window variant: three window tests with a wider range of constants; the status byte starts at "none" and
// becomes 0 when one of the first two tests passes or 1 when the third passes, otherwise the action does not apply.
int32_t action_window_b(uint32_t player, uint32_t owner) {
    constexpr float kScale = 4.0f;
    constexpr float kOffsetA = 1.0f;
    constexpr float kOffsetB = 12.0f;
    constexpr float kOffsetC = 14.0f;
    constexpr float kDoubled = 2.0f;
    constexpr float kSlopeScale = 0x1.333332p+0f;     // game value 1.19999993
    constexpr float kSlopeOffsetD = 0x1.B33332p+2f;   // game value 6.79999971
    constexpr float kSlopeOffsetE = 0x1.333332p+2f;   // game value 4.79999971
    GuestFrame frame(48);  // eight saved registers, return address and three local words
    const uint32_t ownerRecord = load<uint32_t>(owner + kPlayerActionOwner);
    store<uint8_t>(frame[kStatusLocal], static_cast<uint8_t>(kNoResult));
    const float count = static_cast<float>(load<uint8_t>(player + 1));
    const float zero = 0.0f;
    const float windowA = (count * 1.0f) / kScale + kOffsetA;
    const float windowB = (count * zero) / kScale + kOffsetB;
    const float windowC = (count * kDoubled) / kScale + kOffsetC;
    const float slope = -(count * kSlopeScale) / kScale;
    const float windowD = slope + kSlopeOffsetD;
    const float windowE = slope + kSlopeOffsetE;

    const int32_t side = load<int8_t>(owner + 15);
    const uint32_t entity = load<uint32_t>(player + 12);
    bool secondTest = false;
    if (call_game<int32_t>(kWindowFunction, owner, side, entity, zero, windowB, windowD) == 0) {
        secondTest = call_game<int32_t>(kPositionFunction, owner, windowA) == 0;
    }
    if (secondTest) {
        const int32_t sideAgain = load<int8_t>(owner + 15);
        const uint32_t entityAgain = load<uint32_t>(player + 12);
        if (call_game<int32_t>(kWindowFunction, owner, sideAgain, entityAgain, kScale, windowC, windowE) != 0) {
            store<uint8_t>(frame[kStatusLocal], 1);
        }
    } else {
        store<uint8_t>(frame[kStatusLocal], 0);
    }
    // None of the three tests passed: the action does not apply (and the status roll is not made).
    if (load<uint8_t>(frame[kStatusLocal]) == kNoResult) return 0;
    const uint32_t phase = choose_phase(player, owner, frame[kStatusLocal], true);
    if (phase == 0) return 0;
    return commit_action(player, owner, ownerRecord, phase);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07CA74, ai_action_window_position_windows, game::player::action_window_a)
VS2_GAME_FUNCTION(0x0C07CBB4, ai_action_window_three_tests, game::player::action_window_b)
VS2_GAME_FUNCTION(0x0C07CD40, ai_action_after_cross, game::player::action_after_cross)
