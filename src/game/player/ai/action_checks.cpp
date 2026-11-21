// AI action checks that compare the player's heading with the heading recorded in the record it points to.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOwnerOffset = 0xD00;             // word of a player: the record it points to (3328)
constexpr uint32_t kPlayerMode = 0x01;               // byte of a player: mode, 0..2 are the low modes
constexpr uint32_t kPlayerHeadingA = 12;             // word: heading the player came from (low 16 bits are angle units)
constexpr uint32_t kPlayerHeadingB = 16;             // word: heading the player is moving towards
constexpr uint32_t kPlayerPhase = 0x00;              // byte: set to 5 when the check passes
constexpr uint32_t kPlayerSavedHeading = 20;         // word: receives the owner's heading when the check passes
constexpr uint32_t kOtherSpeed = 1144;               // float of the other record: tested against kSlowSpeed
constexpr uint32_t kOwnerHeading = 244;              // halfword of the owner record: its heading
constexpr uint32_t kOwnerFlags = 180;                // word of the owner record: flag bits
constexpr uint32_t kOwnerSpeed = 252;                // float of the owner record
constexpr uint32_t kOwnerCategoryKey = 628;          // offset of the sub-record handed to the classifier
constexpr uint32_t kContextWorld = 4;                // in the context: address of the world record
constexpr uint32_t kWorldMatchFlag = 14680;          // byte of the world record
constexpr uint32_t kFlagMask = 0xC;                  // owner flag bits that make a fast owner count
constexpr float kFastSpeed = 0x1.419998p+4f;         // game value 20.0999985
constexpr float kSlowSpeed = 0x1.233332p+3f;         // game value 9.09999943
constexpr float kAnglesPerDegree = 0x1.6C16C0p+7f;   // 65536 / 360 as the game rounds it (182.044434)
constexpr int32_t kWideLimit = 12287;                // heading difference limit, in angle units (about 67 degrees)
constexpr int32_t kToleranceSlow = 40;               // degrees
constexpr int32_t kToleranceFast = 60;               // degrees
constexpr uint32_t kPassedPhase = 5;
constexpr uint32_t kClassifyFunction = 0x0C05D1B2;   // (sub-record, other): category code in the low byte

// |value| with the sign handled the way the original does it (negate when negative), as 16-bit angle units.
uint32_t angle_magnitude(int32_t difference) {
    const int32_t magnitude = difference >= 0 ? difference : -difference;
    return static_cast<uint32_t>(magnitude) & 0xFFFF;
}

constexpr uint32_t kOwnerHoldFlag = 0x20;            // owner flag bit: the count below advances
constexpr uint32_t kMaxCount = 4;
constexpr uint32_t kOtherSlot = 15;                  // signed byte of the other player: its slot index
constexpr uint32_t kContextSlotRecords = 76;         // in the context: words indexed by slot
constexpr uint32_t kSlotRecordIndex = 776;           // word of a slot record: index into the second table
constexpr uint32_t kContextIndexRecords = 196;       // in the context: words indexed by that index
constexpr uint32_t kPairFlag = 208;                  // byte of the pair sub-record
constexpr uint32_t kEntityTypeOffset = 17;           // byte of an entity record: type code
constexpr uint32_t kPlayerFacing = 16;               // word of a player: facing angle (low 16 bits)
constexpr uint32_t kPlayerTarget = 24;               // word of a player: receives the nudged facing angle
constexpr uint32_t kAngleFunction = 0x0C0E4EEC;      // player_get_angle16_biased(record)
constexpr int32_t kAngleLimit = 30947;               // facing differences at or above this are left alone
constexpr uint32_t kAngleNudge = 8191;               // step towards the other facing, in angle units
constexpr uint32_t kTypeA = 16, kTypeB = 15;         // entity type codes that count

constexpr uint32_t kPlayerStage = 3;                 // byte of a player: stage, the step only runs at 0
constexpr uint32_t kPlayerTargetHeading = 8;         // word of a player: heading target (low 16 bits are angle units)
constexpr uint32_t kOtherSlot14 = 14;                // signed byte of the other player: side slot
constexpr uint32_t kContextSlotRecords2 = 76;        // in the context: words indexed by that slot
constexpr uint32_t kSlotKindForward = 60;            // byte of a slot record: kind used while moving forward
constexpr uint32_t kSlotKindBackward = 61;           // byte of a slot record: kind used otherwise
constexpr uint32_t kOtherSpeedX = 1136;              // float of the other player
constexpr uint32_t kOtherSpeedZ = 1144;              // float of the other player
constexpr uint32_t kHeadingTable = 0x0C12C1F0;       // words: candidate headings, see below
constexpr uint32_t kHeadingA = 4, kHeadingB = 12, kHeadingC = 20, kHeadingD = 28;
constexpr float kLateralSpeed = 0x1.7Cp+5f;          // game value 47.5
constexpr float kForwardSpeed = 0x1.D0p+4f;          // game value 29.0
constexpr int32_t kHeadingTolerance = 16383;         // a quarter turn - 1, in angle units
constexpr int32_t kKindTwo = 2;
constexpr uint32_t kRefreshFunction = 0x0C0E7654;    // (record, value)

}  // namespace

// Passes (returns 1 and records the owner's heading in the player) when the mode, the owner's speed and the
// category allow it and the player's heading is close enough to the owner's; returns 0 otherwise. Category 0 never
// passes, categories above 2 pass without a heading test, category 1 passes outright when the world flag is 1.
int32_t action_check_heading(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(16);  // three saved registers and the return address
    const uint32_t owner = load<uint32_t>(other + kOwnerOffset);
    if (load<uint8_t>(player + kPlayerMode) <= 2) {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        if (load<int8_t>(world + kWorldMatchFlag) == 0) return 0;
    }
    if (load<float>(owner + kOwnerSpeed) > kFastSpeed) {
        if ((load<uint32_t>(owner + kOwnerFlags) & kFlagMask) == 0) return 0;
    }
    const uint32_t category = call_game<uint32_t>(kClassifyFunction, owner + kOwnerCategoryKey, other) & 0xFF;

    bool testHeading = false;
    if (category == 0) return 0;
    if (category == 1) {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        testHeading = load<int8_t>(world + kWorldMatchFlag) != 1;
    } else if (category == 2) {
        testHeading = true;
    }
    if (testHeading) {
        const int32_t turn = static_cast<int16_t>(load<uint32_t>(player + kPlayerHeadingB) -
                                                  load<uint32_t>(player + kPlayerHeadingA));
        if (static_cast<int32_t>(angle_magnitude(turn)) > kWideLimit) return 0;

        const int32_t degrees = std::fabs(load<float>(other + kOtherSpeed)) < kSlowSpeed ? kToleranceFast
                                                                                          : kToleranceSlow;
        const int32_t tolerance =
            static_cast<int32_t>(op_ftrc(static_cast<float>(degrees) * kAnglesPerDegree));
        const int32_t ownerHeading = load<int16_t>(owner + kOwnerHeading);
        const int32_t offset = static_cast<int16_t>(load<uint32_t>(player + kPlayerHeadingB) -
                                                    static_cast<uint32_t>(ownerHeading));
        if (static_cast<int32_t>(angle_magnitude(offset)) > tolerance) return 0;
    }
    store<uint8_t>(player + kPlayerPhase, static_cast<uint8_t>(kPassedPhase));
    store<uint32_t>(player + kPlayerSavedHeading, load<uint16_t>(owner + kOwnerHeading));
    return 1;
}

// Hold check: the player's count byte (advanced by one, capped at 4, when the owner has the hold flag) must be non-zero
// and the pair of entities of the other player's slot must be of the right types. Returns 1 when it holds, and in that
// case nudges the player's target facing (+0x18) by 8191 angle units towards the pair's facing when the two are less
// than 30947 apart.
int32_t action_check_hold(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(20);  // two saved registers, return address and two local words
    const uint32_t owner = load<uint32_t>(other + kOwnerOffset);
    uint32_t count = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerMode)));
    if ((load<uint32_t>(owner + kOwnerFlags) & kOwnerHoldFlag) != 0) {
        const int32_t next = static_cast<int32_t>((count & 0xFF) + 1);
        if (next < 0) {
            count = 0;  // unreachable for a byte count, but the original tests for it
        } else if (next > static_cast<int32_t>(kMaxCount)) {
            count = kMaxCount;
        } else {
            count = static_cast<uint32_t>(next);
        }
    }
    const uint32_t clamped = count & 0xFF;
    if (clamped == 0) return 0;

    const int32_t slot = load<int8_t>(other + kOtherSlot);
    const uint32_t slotRecord = load<uint32_t>(context.address + kContextSlotRecords + 4 * static_cast<uint32_t>(slot));
    const uint32_t index = load<uint32_t>(slotRecord + kSlotRecordIndex);
    const uint32_t indexRecord = load<uint32_t>(context.address + kContextIndexRecords + 4 * index);
    const uint32_t pairOwner = load<uint32_t>(indexRecord + kOwnerOffset);
    const uint32_t pair = pairOwner + kOwnerCategoryKey;
    const uint8_t typeA = load<uint8_t>(load<uint32_t>(pair) + kEntityTypeOffset);
    const uint8_t typeB = load<uint8_t>(load<uint32_t>(pair + 4) + kEntityTypeOffset);

    uint32_t holds = 0;
    if (typeA == kTypeA || typeA == kTypeB) {
        holds = 1;
    } else if (clamped == kMaxCount && load<uint8_t>(pair + kPairFlag) == 1 &&
               (typeB == kTypeA || typeB == kTypeB)) {
        holds = 1;
    }
    if (holds != 1) return static_cast<int32_t>(holds);

    const uint32_t angle = call_game<uint32_t>(kAngleFunction, pairOwner);
    const int32_t difference = static_cast<int16_t>(angle - load<uint32_t>(player + kPlayerFacing));
    const int32_t magnitude = difference >= 0 ? difference : -difference;
    if (magnitude >= kAngleLimit) return static_cast<int32_t>(holds);
    const uint32_t step = difference >= 0 ? 0u - kAngleNudge : kAngleNudge;
    store<uint32_t>(player + kPlayerTarget, (load<uint32_t>(player + kPlayerFacing) + step) & 0xFFFF);
    return static_cast<int32_t>(holds);
}

// Picks a new heading target from the table at 0x0C12C1F0 for a player whose stage is 0, according to the other
// player's speeds (|x| above 47.5, else |z| above 29), its slot's kind byte and its side slot, but only when the
// current target is less than a quarter turn from the heading the choice is based on. Returns 1 (after resetting the
// stage and byte 0 and refreshing the owner's table) when a target was set, else 0.
int32_t action_pick_heading(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(24);  // four saved registers, return address and one local word
    if (load<int8_t>(player + kPlayerStage) != 0) return 0;

    const int32_t side = load<int8_t>(other + kOtherSlot14);
    const uint32_t record = load<uint32_t>(context.address + kContextSlotRecords2 + 4 * static_cast<uint32_t>(side));
    const uint32_t current = load<uint32_t>(player + kPlayerTargetHeading);
    const auto closeTo = [current](uint32_t base) {
        const int32_t difference = static_cast<int16_t>(current - base);
        const int32_t magnitude = difference >= 0 ? difference : -difference;
        return static_cast<int32_t>(static_cast<uint32_t>(magnitude) & 0xFFFF) < kHeadingTolerance;
    };
    const auto sideIsZero = [other]() { return load<int8_t>(other + kOtherSlot14) == 0; };

    bool picked = false;
    uint32_t target = 0;
    if (std::fabs(load<float>(other + kOtherSpeedX)) > kLateralSpeed) {
        const int8_t kind = load<float>(other + kOtherSpeedX) > 0.0f ? load<int8_t>(record + kSlotKindForward)
                                                                      : load<int8_t>(record + kSlotKindBackward);
        if (kind == kKindTwo) {
            const uint32_t base = load<uint32_t>(kHeadingTable + (sideIsZero() ? kHeadingD : kHeadingB));
            if (closeTo(base)) {
                const bool forward = load<float>(other + kOtherSpeedZ) > 0.0f;
                target = load<uint32_t>(kHeadingTable + (forward ? kHeadingC : kHeadingA));
                picked = true;
            }
        } else {
            const uint32_t base = load<uint32_t>(kHeadingTable + (sideIsZero() ? kHeadingB : kHeadingD));
            if (closeTo(base)) {
                target = load<uint32_t>(kHeadingTable + (sideIsZero() ? kHeadingD : kHeadingB));
                picked = true;
            }
        }
    } else if (std::fabs(load<float>(other + kOtherSpeedZ)) > kForwardSpeed) {
        const bool forward = load<float>(other + kOtherSpeedZ) > 0.0f;
        const uint32_t base = load<uint32_t>(kHeadingTable + (forward ? kHeadingC : kHeadingA));
        if (closeTo(base)) {
            target = load<uint32_t>(kHeadingTable + (sideIsZero() ? kHeadingD : kHeadingB));
            picked = true;
        }
    }
    if (!picked) return 0;

    store<uint32_t>(player + kPlayerTargetHeading, target);
    store<uint8_t>(player + kPlayerPhase, 0);
    const uint32_t owner = load<uint32_t>(other + kOwnerOffset);
    call_game<void>(kRefreshFunction, owner, static_cast<int32_t>(load<int8_t>(player + kPlayerPhase)));
    store<uint8_t>(player + kPlayerStage, 0);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07CFF8, ai_action_check_heading, game::player::action_check_heading)
VS2_GAME_FUNCTION(0x0C07D8E4, ai_action_check_hold, game::player::action_check_hold)
VS2_GAME_FUNCTION(0x0C07D9D0, ai_action_pick_heading, game::player::action_pick_heading)
