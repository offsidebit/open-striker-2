// Motion initialisation for a state: clears the motion and turn state, then loads the state's default parameters.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kMotionDirtyFlag = 177;          // byte: non-zero when the motion fields need clearing first
constexpr uint32_t kResetMotionFunction = 0x0C076EDC;     // player_reset_motion(player)
constexpr uint32_t kResetTurnStateFunction = 0x0C0793BC;  // player_reset_turn_state(player)

// Parameter fields written at the end (offsets in the player): two triples of floats (both set to (0, 1.2, 0)), two
// float pairs and two scalars. What they mean in game terms has not been established.
constexpr uint32_t kVectorA = 0x24;                 // x, y, z floats
constexpr uint32_t kVectorB = 0x6C;                 // x, y, z floats
constexpr uint32_t kPairA = 0x78;                   // two floats
constexpr uint32_t kPairB = 0x54;                   // two floats
constexpr uint32_t kStateFlag = 0xB0;               // byte: set to 1
constexpr uint32_t kStateCounter = 0x8C;            // word: set to 100
constexpr float kUp = 0x1.333332p+0f;               // game value 1.19999993
constexpr float kPairAValue = 13.0f;
constexpr float kPairBValue = 6.0f;
constexpr uint32_t kCounterStart = 100;

}  // namespace

// Resets the motion fields (only when flagged) and the turn state, then stores the default parameters.
void init_motion_state(uint32_t player) {
    {
        GuestFrame frame(8);  // saved register and return address
        if (load<int8_t>(player + kMotionDirtyFlag) != 0) call_game<void>(kResetMotionFunction, player);
        call_game<void>(kResetTurnStateFunction, player);
    }
    constexpr float kZero = 0.0f;
    store<float>(player + kVectorB, kZero);
    store<float>(player + kVectorA, kZero);
    store<float>(player + kVectorB + 4, kUp);
    store<float>(player + kVectorA + 4, kUp);
    store<float>(player + kVectorB + 8, kZero);
    store<float>(player + kVectorA + 8, kZero);
    store<float>(player + kPairA, kPairAValue);
    store<float>(player + kPairA + 4, kPairAValue);
    store<float>(player + kPairB, kPairBValue);
    store<float>(player + kPairB + 4, kPairBValue);
    store<uint8_t>(player + kStateFlag, 1);
    store<uint32_t>(player + kStateCounter, kCounterStart);
}

// Initialisation for the first state variant: clears motion and turn state, then loads one of two parameter sets
// depending on the halfword at +8 of the context's +0x34 record (1 selects the second set).
void init_state_a(uint32_t player, ContextPointer context) {
    constexpr uint32_t kContextModeRecord = 52;       // in the context: record whose halfword at +8 selects the set
    constexpr uint32_t kModeOffset = 8;
    constexpr uint32_t kBeginFloats = 0x00;           // three floats at +0 (x, y, z of the start position)
    constexpr uint32_t kFieldA = 108, kFieldB = 24, kFieldC = 36;  // floats that get the same value
    constexpr uint32_t kHalfA = 112, kHalfB = 28, kHalfC = 40;     // floats set to 0.5
    constexpr uint32_t kBigA = 116, kBigB = 32, kBigC = 44;        // floats set to 34.0
    constexpr uint32_t kKindByte = 176;                // byte: set to 17
    {
        GuestFrame frame(8);  // saved register and return address
        call_game<void>(kResetMotionFunction, player);
        call_game<void>(kResetTurnStateFunction, player);
    }
    if (load<int16_t>(load<uint32_t>(context.address + kContextModeRecord) + kModeOffset) == 1) {
        constexpr float kStartX = 5.0f, kStartY = 1.0f, kStartZ = 42.0f;
        store<float>(player + kBeginFloats, kStartX);
        store<float>(player + kBeginFloats + 4, kStartY);
        store<float>(player + kBeginFloats + 8, kStartZ);
        store<float>(player + kFieldA, kStartX);
        store<float>(player + kFieldB, kStartX);
        store<float>(player + kFieldC, kStartX);
    } else {
        constexpr float kStartX = 18.0f, kStartY = 2.0f, kStartZ = 36.0f;
        store<float>(player + kBeginFloats, kStartX);
        store<float>(player + kBeginFloats + 4, kStartY);
        store<float>(player + kBeginFloats + 8, kStartZ);
        store<float>(player + kFieldA, 0.0f);
        store<float>(player + kFieldB, 0.0f);
        store<float>(player + kFieldC, 0.0f);
    }
    constexpr float kHalf = 0.5f, kBig = 34.0f;
    store<float>(player + kHalfA, kHalf);
    store<float>(player + kHalfB, kHalf);
    store<float>(player + kHalfC, kHalf);
    store<float>(player + kBigA, kBig);
    store<float>(player + kBigB, kBig);
    store<float>(player + kBigC, kBig);
    store<uint8_t>(player + kKindByte, 17);
}

// Initialisation for the second state variant: clears motion and turn state, zeroes three flag bytes, then derives
// the parameters from the record the context's current slot selects (two float scalings and a signed 16-bit angle
// whose sign comes from a byte of that record) and sets fixed values for the rest.
void init_state_b(uint32_t player, ContextPointer context) {
    constexpr uint32_t kContextCurrent = 24;          // in the context: record whose byte at +8 selects the slot
    constexpr uint32_t kCurrentSlotByte = 8;
    constexpr uint32_t kContextSlotRecords = 76;      // in the context: words indexed by slot
    constexpr uint32_t kFlagA = 177, kFlagB = 176, kFlagC = 95;      // bytes cleared
    constexpr uint32_t kRecordWidth = 76, kRecordHeight = 68;        // floats of the slot record that are scaled
    constexpr uint32_t kRecordSide = 48;              // byte of the slot record: selects the sign of the angle
    constexpr uint32_t kAngleField = 196;             // word of the player: receives the signed angle
    constexpr float kWidthScale = 0x1.4CCCCCp-1f;     // game value 0.649999976
    constexpr float kHeightScale = 0x1.B33332p-1f;    // game value 0.849999964
    constexpr float kRate = 0x1.999998p+0f;          // game value 1.5999999
    constexpr int32_t kAngle = 8192;
    // The record is read in the delay slot of the first call, before the reset runs.
    const uint32_t current = load<uint32_t>(context.address + kContextCurrent);
    const uint32_t slot = load<uint8_t>(current + kCurrentSlotByte);
    const uint32_t record = load<uint32_t>(context.address + kContextSlotRecords + 4 * slot);
    {
        GuestFrame frame(12);  // two saved registers and the return address
        call_game<void>(kResetMotionFunction, player);
        call_game<void>(kResetTurnStateFunction, player);
    }
    store<uint8_t>(player + kFlagA, 0);
    store<uint8_t>(player + kFlagB, 0);
    store<uint8_t>(player + kFlagC, 0);
    const float scaledWidth = load<float>(record + kRecordWidth) * kWidthScale;
    store<float>(player + 108, scaledWidth);
    store<float>(player + 24, scaledWidth);
    store<float>(player + 36, scaledWidth);
    const float scaledHeight = load<float>(record + kRecordHeight) * kHeightScale;
    store<float>(player + 116, scaledHeight);
    store<float>(player + 32, scaledHeight);
    store<float>(player + 44, scaledHeight);

    const auto signedAngle = [&]() { return load<int8_t>(record + kRecordSide) == 0 ? kAngle : -kAngle; };
    uint32_t angle;
    if (signedAngle() < 0) {
        angle = 0u - (static_cast<uint32_t>(0 - signedAngle()) & 0xFFFF);
    } else {
        angle = static_cast<uint32_t>(signedAngle()) & 0xFFFF;
    }
    store<uint32_t>(player + kAngleField, angle);
    store<float>(player + 28, kRate);
    store<float>(player + 112, kRate);
    store<float>(player + 40, kRate);
    store<float>(player + 120, 9.0f);
    store<float>(player + 124, 9.0f);
    store<float>(player + 84, -5.5f);
    store<float>(player + 88, -5.5f);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07725A, player_init_state_two_param_sets, game::player::init_state_a)
VS2_GAME_FUNCTION(0x0C077CA4, player_init_state_from_slot_record, game::player::init_state_b)
VS2_GAME_FUNCTION(0x0C077F18, player_init_motion_state, game::player::init_motion_state)
