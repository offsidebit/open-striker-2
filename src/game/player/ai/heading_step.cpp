// The per-frame heading step of an AI-controlled player: depending on the AI record's state code the player's
// heading (a 16-bit angle at player +44) is turned toward the wanted heading, held, or advanced by the stored rate.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTurnToward = 0x0C067C74;     // ai_turn_toward(ai, player)
constexpr uint32_t kScanRing =
    0x0C064B00;       // ai_step_heading_to_track(player): angle step found by scanning the track ring
constexpr uint32_t kRatioRoundUp = 0x0C109E6A;   // ratio_round_up(a, b): a / b in whole units, rounded up

// Fields of the AI record (first parameter).
constexpr uint32_t kAiTarget = 0;         // word: record whose words +0 is a state id and floats +120/+124 a window
constexpr uint32_t kAiLink = 4;           // word: record whose bytes +17 and +24 describe the linked entity
constexpr uint32_t kAiHeading = 12;       // word: heading written back (16-bit angle)
constexpr uint32_t kAiDelta = 16;         // word: the heading change of the last step (sign-extended 16 bits)
constexpr uint32_t kAiAnchor = 32;        // word: reference angle
constexpr uint32_t kAiHolding = 112;      // byte: non-zero while the step is suspended
constexpr uint32_t kAiFlag125 = 125;      // byte
constexpr uint32_t kAiFlag137 = 137;      // byte
constexpr uint32_t kAiState = 138;        // byte: state code selecting the behaviour
constexpr uint32_t kAiFlag208 = 208;      // byte
constexpr uint32_t kAiStepTotal = 172;    // word: signed 16-bit angle from the anchor to the player's heading
constexpr uint32_t kAiRate = 176;         // word: signed heading change per step
constexpr uint32_t kAiGoal = 184;         // word: wanted heading handed to ai_turn_toward

// Fields of the player record (second parameter).
constexpr uint32_t kPlayerSlot = 12;      // s8: index into the match table at context +1040
constexpr uint32_t kPlayerSide = 14;      // s8: index into the context's records at +84
constexpr uint32_t kPlayerHeading = 44;   // word: heading, low 16 bits
constexpr uint32_t kPlayerCode = 68;      // s16: action code
constexpr uint32_t kPlayerClock = 1184;   // float: position along the current action
constexpr uint32_t kPlayerLength = 1192;  // float: length of the current action

// Fields of the team record (+3328 of the player).
constexpr uint32_t kTeamLimit = 96;       // s16: heading limit used by the hold case
constexpr uint32_t kTeamSwitch = 103;     // byte
constexpr uint32_t kTeamHoldFlag = 964;   // byte
constexpr uint32_t kTeamLink = 132;       // word
constexpr uint32_t kTeamSlotFlag = 480;   // word

// Fields of the context record (r14).
constexpr uint32_t kContextSides = 84;    // words: per-side records, float +116 is the goal
constexpr uint32_t kContextSlots = 40;    // word: base of the table at +1040 of per-slot words
constexpr uint32_t kContextControl = 8;   // word: record with the word at +100
constexpr uint32_t kSlotTable = 1040;

// State codes of the AI record (byte +138) that this step distinguishes; others use the plain window test.
enum StateCode : uint8_t {
    kStateRunA = 1,        // 1, 24 (without a slot flag) and 26 follow the slot table
    kStateTurnA = 2,       // 2 and 13 turn toward the team's heading limit
    kStateTrackA = 5,      // 5 and 12 hold the step unless byte +125 is set
    kStateTrackB = 12,
    kStateTurnB = 13,
    kStateCircle = 16,     // circling, together with certain action codes
    kStateWindow = 24,
    kStateRunB = 26,
    kStateRatio = 61,      // rate clamp for three target ids
    kStateFollowA = 80,    // 80, 82 and 83 turn toward the side record's goal
    kStateFollowB = 82,
    kStateFollowC = 83,
};

// Advances the player's heading by the stored rate and the AI heading by the last delta.
void advance(uint32_t ai, uint32_t player) {
    const uint32_t heading = (load<uint32_t>(player + kPlayerHeading) +
                              static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ai + kAiRate)))) &
                             0xFFFF;
    store<uint32_t>(player + kPlayerHeading, heading);
    store<uint32_t>(ai + kAiHeading, (load<uint32_t>(ai + kAiHeading) + load<uint32_t>(ai + kAiDelta)) & 0xFFFF);
}

// Advances while the player's clock lies inside the target's window: leaves when the window's first float (+120)
// is above the clock, advances when its second float (+124) is.
void window_advance(uint32_t ai, uint32_t player) {
    const uint32_t target = load<uint32_t>(ai + kAiTarget);
    const float clock = load<float>(player + kPlayerClock);
    if (load<float>(target + 120) > clock) return;
    if (load<float>(target + 124) > clock) advance(ai, player);
}

// Clears the step rate and delta.
void reset_step(uint32_t ai) {
    store<uint32_t>(ai + kAiDelta, 0);
    store<uint32_t>(ai + kAiRate, 0);
    store<uint32_t>(ai + kAiStepTotal, 0);
}

// Runs ai_turn_toward and records the heading change it produced.
void turn_and_record(uint32_t ai, uint32_t player, uint32_t before) {
    call_game<void>(kTurnToward, ai, player);
    const uint32_t heading = load<uint32_t>(player + kPlayerHeading) & 0xFFFF;
    store<uint32_t>(ai + kAiHeading, heading);
    store<int32_t>(ai + kAiDelta, static_cast<int16_t>(heading - before));
}

}  // namespace

// ai_heading_step @0C06C860: heading step of an AI record `ai` for `player`. Nothing happens while the AI's byte +112
// is set. Otherwise the state code at +138 selects the behaviour (see the cases below).
void ai_heading_step(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr float kRingMin = 2.0f, kRingMax = 7.0f;  // clock window of the circling case
    constexpr float kRingBase = -2.0f;
    constexpr float kRateDivisor = 14.0f;
    constexpr float kRateTrigger = 195.0f;
    constexpr int32_t kRateUnit = 2730;
    constexpr uint16_t kCodeA = 514, kCodeB = 511, kCodeC = 515, kCodeD = 516, kCodeE = 519;
    constexpr uint32_t kIdLow = 397;
    constexpr uint32_t kIdRatio1 = 897, kIdRatio2 = 898, kIdRatio3 = 899;
    constexpr uint32_t kLinkType = 17;
    constexpr uint32_t kLinkFlag = 24;
    constexpr uint32_t kTeamStep = 364;
    constexpr uint32_t kTeamStepWrap = 65172;  // -364 as an unsigned word
    constexpr int32_t kControlMinimum = 12;
    constexpr uint32_t kControlValue = 100;

    SavedMacl saved_macl;
    GuestFrame frame(28);  // three saved registers, fr15, the return address, MACL and one local word

    const uint32_t code = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerCode)));
    float clock = load<float>(player + kPlayerClock);
    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);

    const bool circling_code = (code & 0xFFFF) == kCodeA || (code & 0xFFFF) == kCodeB || (code & 0xFFFF) == kCodeC ||
                               (code & 0xFFFF) == kCodeD || (code & 0xFFFF) == kCodeE;
    if (load<uint8_t>(ai + kAiState) == kStateCircle && circling_code && clock > kRingMin && kRingMax > clock) {
        // Circling: rate from how many whole units remain on the action; the heading follows the ring scan.
        const int32_t units = call_game<int32_t>(kRatioRoundUp, clock + kRingBase, load<float>(player + kPlayerLength));
        const float ratio = static_cast<float>(units);
        store<uint32_t>(frame[0], load<uint32_t>(player + kPlayerHeading) & 0xFFFF);
        store<uint32_t>(ai + kAiGoal, call_game<uint32_t>(kScanRing, player));
        call_game<void>(kTurnToward, ai, player);
        const uint32_t heading = load<uint32_t>(player + kPlayerHeading) & 0xFFFF;
        store<uint32_t>(ai + kAiHeading, heading);
        store<int32_t>(ai + kAiDelta, static_cast<int16_t>(heading - load<uint32_t>(frame[0])));
        if (ratio == 0.0f) {
            store<uint32_t>(ai + kAiRate, 0);
            store<uint32_t>(ai + kAiStepTotal, 0);
            return;
        }
        store<int32_t>(ai + kAiStepTotal,
                       static_cast<int16_t>(load<uint32_t>(player + kPlayerHeading) - load<uint32_t>(ai + kAiAnchor)));
        const int32_t total = load<int32_t>(ai + kAiStepTotal);
        const uint32_t magnitude =
            total >= 0 ? (static_cast<uint32_t>(total) & 0xFFFF) : (-(static_cast<uint32_t>(-total) & 0xFFFF));
        const float scaled = static_cast<float>(static_cast<int32_t>(magnitude)) / ratio;
        store<uint32_t>(ai + kAiRate, op_ftrc(scaled));
        return;
    }

    if (load<uint8_t>(ai + kAiHolding) != 0) return;

    switch (load<uint8_t>(ai + kAiState)) {
        case kStateTurnA:
        case kStateTurnB: {
            if (load<uint32_t>(load<uint32_t>(ai + kAiTarget)) == kIdLow) return;
            if (load<uint8_t>(team + kTeamHoldFlag) == 1) {
                advance(ai, player);
                return;
            }
            bool aimed = false;
            if (load<uint8_t>(ai + kAiFlag208) == 1) {
                const uint32_t link = load<uint32_t>(ai + kAiLink);
                const uint8_t type = load<uint8_t>(link + kLinkType);
                if (type != 2 && type != 13) {
                    if (load<uint8_t>(load<uint32_t>(ai + kAiLink) + kLinkFlag) == 1) {
                        aimed = true;
                    } else {
                        aimed = !(load<int32_t>(load<uint32_t>(context.address + kContextControl) + kControlValue) <
                                  kControlMinimum);
                    }
                } else {
                    aimed = false;
                }
            } else {
                aimed = true;
            }
            if (aimed && load<int8_t>(team + kTeamSwitch) != 0) {
                advance(ai, player);
                return;
            }
            // Turn toward the team's limit, at most kTeamStep per step.
            const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(team + kTeamLimit)) -
                                                            load<uint32_t>(player + kPlayerHeading));
            const uint32_t distance = difference >= 0 ? static_cast<uint32_t>(difference) & 0xFFFF
                                                      : (-static_cast<uint32_t>(difference)) & 0xFFFF;
            uint32_t target;
            if (static_cast<int32_t>(distance) >= static_cast<int32_t>(kTeamStep)) {
                target =
                    (load<uint32_t>(player + kPlayerHeading) + (difference >= 0 ? kTeamStep : kTeamStepWrap)) & 0xFFFF;
            } else {
                target = static_cast<uint32_t>(load<int16_t>(team + kTeamLimit)) & 0xFFFF;
            }
            const uint32_t heading = load<uint32_t>(player + kPlayerHeading);
            store<int32_t>(ai + kAiDelta, static_cast<int16_t>(target - heading));
            store<uint32_t>(player + kPlayerHeading, target & 0xFFFF);
            store<uint32_t>(ai + kAiHeading, target);
            return;
        }
        case kStateWindow:
            if (load<uint32_t>(team + kTeamSlotFlag) != 0) {
                window_advance(ai, player);
                return;
            }
            [[fallthrough]];
        case kStateRunA:
        case kStateRunB: {
            const uint32_t slots = kSlotTable + load<uint32_t>(context.address + kContextSlots);
            const int32_t slot = load<int8_t>(player + kPlayerSlot);
            if (load<int32_t>(slots + 4 * static_cast<uint32_t>(slot)) != 1) {
                reset_step(ai);
                return;
            }
            const uint32_t before = load<uint32_t>(player + kPlayerHeading) & 0xFFFF;
            store<uint32_t>(frame[0], before);
            store<uint32_t>(ai + kAiGoal, load<uint32_t>(team + kTeamLink));
            call_game<void>(kTurnToward, ai, player);
            store<uint32_t>(ai + kAiHeading, load<uint32_t>(player + kPlayerHeading) & 0xFFFF);
            store<uint32_t>(player + kPlayerHeading,
                            (load<uint32_t>(player + kPlayerHeading) +
                             static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ai + kAiRate)))) &
                                0xFFFF);
            const uint32_t now = load<uint32_t>(ai + kAiHeading);
            store<uint32_t>(ai + kAiHeading, (now - load<uint32_t>(frame[0]) + now) & 0xFFFF);
            return;
        }
        case kStateTrackA:
        case kStateTrackB:
            if (load<int8_t>(ai + kAiFlag125) != 1) {
                window_advance(ai, player);
                return;
            }
            reset_step(ai);
            return;
        case kStateRatio: {
            const uint32_t id = load<uint32_t>(load<uint32_t>(ai + kAiTarget));
            if (id == kIdRatio1 || id == kIdRatio2 || id == kIdRatio3) {
                const int32_t rate = load<int32_t>(ai + kAiRate);
                const uint32_t absolute = rate >= 0 ? static_cast<uint32_t>(rate) : -static_cast<uint32_t>(rate);
                const uint32_t magnitude = absolute & 0xFFFF;
                if (static_cast<float>(static_cast<int32_t>(magnitude)) > kRateTrigger) {
                    const int32_t sign = load<int32_t>(ai + kAiRate) >= 0 ? 1 : -1;
                    const float units = static_cast<float>(static_cast<int32_t>(multiply_32(kRateUnit, sign)));
                    store<uint32_t>(ai + kAiRate, op_ftrc(units / kRateDivisor));
                }
            }
            window_advance(ai, player);
            return;
        }
        case kStateFollowA:
        case kStateFollowB:
        case kStateFollowC: {
            if (load<uint8_t>(ai + kAiFlag137) != 0) {
                const uint32_t target = load<uint32_t>(ai + kAiTarget);
                if (clock > load<float>(target + 124)) return;  // fr15 still holds the clock
                const uint32_t before = load<uint32_t>(player + kPlayerHeading) & 0xFFFF;
                store<uint32_t>(frame[0], before);
                const uint32_t side =
                    load<uint32_t>(context.address + kContextSides +
                                   4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide))));
                store<uint32_t>(ai + kAiGoal, load<uint32_t>(side + 116));
                turn_and_record(ai, player, load<uint32_t>(frame[0]));
                return;
            }
            window_advance(ai, player);
            return;
        }
        default: window_advance(ai, player); return;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06C860, ai_heading_step, game::player::ai_heading_step)
