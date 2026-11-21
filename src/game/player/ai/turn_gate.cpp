// Decides how far a player may turn towards a target and reports the stage reached.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOwnerOffset = 0xD00;              // word of a player: the record it points to (3328)
constexpr uint32_t kSlotByte = 14;                    // signed byte of the second player: its slot
constexpr uint32_t kPartnerSlotByte = 15;             // signed byte of the second player: partner slot
constexpr uint32_t kContextSlotRecords = 76;          // in the context: words indexed by slot
constexpr uint32_t kContextIndexRecords = 196;        // in the context: words indexed by a slot record's index
constexpr uint32_t kSlotRecordIndex = 776;            // word of a slot record: index into the second table
constexpr uint32_t kSlotRecordValue = 88;             // word of a slot record: copied into the first record
constexpr uint32_t kOwnerHeading = 132;               // halfword of an owner record: heading (also a word, see below)
constexpr uint32_t kPartnerHeading = 124;             // halfword of the partner's owner record: heading
constexpr uint32_t kFirstValue = 4;                   // word of the first record: value, also written at the end
constexpr uint32_t kFirstLevel = 0;                   // byte of the first record: level 0..2 picks the ratio
constexpr uint32_t kNoStage = 19;                     // stage value meaning "nothing happened"
constexpr uint32_t kStageAccept = 6;                  // stage value when the turn is allowed
constexpr float kAnglesPerDegree = 0x1.6C16C0p+7f;    // game value 182.044434 (65536 / 360)
constexpr float kRatioLevel0 = 0x1.4p+0f;             // 1.25
constexpr float kRatioLevel1 = 0x1.333332p+0f;        // game value 1.19999993
constexpr float kRatioLevel2 = 0x1.266666p+0f;        // game value 1.14999998
constexpr float kRatioOther = 0x1.199998p+0f;         // game value 1.0999999
constexpr float kDegreesKind1 = 135.0f;
constexpr float kDegreesKind2 = 112.5f;
constexpr uint32_t kRefreshFunction = 0x0C0E7654;     // (record, stage)
constexpr uint32_t kStageFunction = 0x0C07BF82;       // (first, second, &stage): non-zero when it decided the stage
constexpr uint32_t kFallbackFunction = 0x0C07C004;    // (second): value to store when the stage function decided
constexpr uint32_t kKindFunction = 0x0C07C254;        // (first, second): kind 0..3, low byte

}  // namespace

// Turn gate between two players: refreshes the second player's owner record, then either lets the stage function
// decide (storing the fallback value) or, from the kind the kind function reports and the heading difference
// between the owner and the partner's owner, accepts the turn (stage 6) or not (stage 0). The first record's
// word at +4 receives the slot record's value first and the owner's heading word at the end (only for stages
// below 19).
void turn_gate(uint32_t first, uint32_t second, ContextPointer context) {
    GuestFrame frame(20);  // three saved registers, return address and one local word
    const uint32_t ctx = context.address;
    const uint32_t owner = load<uint32_t>(second + kOwnerOffset);
    const int32_t slot = load<int8_t>(second + kSlotByte);
    const uint32_t slotRecord = load<uint32_t>(ctx + kContextSlotRecords + 4 * static_cast<uint32_t>(slot));
    store<uint8_t>(frame[0], static_cast<uint8_t>(kNoStage));
    store<uint32_t>(first + kFirstValue, load<uint32_t>(slotRecord + kSlotRecordValue));
    call_game<void>(kRefreshFunction, owner, 0);

    uint32_t value;
    if (call_game<uint32_t>(kStageFunction, first, second, frame[0]) != 0) {
        value = call_game<uint32_t>(kFallbackFunction, second);
    } else {
        const uint32_t kind = call_game<uint32_t>(kKindFunction, first, second) & 0xFF;
        if (kind != 0) {
            const int32_t partnerSlot = load<int8_t>(second + kPartnerSlotByte);
            const uint32_t partnerSlotRecord =
                load<uint32_t>(ctx + kContextSlotRecords + 4 * static_cast<uint32_t>(partnerSlot));
            const uint32_t index = load<uint32_t>(partnerSlotRecord + kSlotRecordIndex);
            const uint32_t partnerRecord = load<uint32_t>(ctx + kContextIndexRecords + 4 * index);
            const uint32_t partnerOwner = load<uint32_t>(partnerRecord + kOwnerOffset);
            const int32_t difference = static_cast<int16_t>(
                load<int16_t>(owner + kOwnerHeading) - load<int16_t>(partnerOwner + kPartnerHeading));
            const int32_t magnitude = difference >= 0 ? difference : -difference;
            const int32_t angle = static_cast<int32_t>(static_cast<uint32_t>(magnitude) & 0xFFFF);

            float ratio;
            switch (load<uint8_t>(first + kFirstLevel)) {
                case 0: ratio = kRatioLevel0; break;
                case 1: ratio = kRatioLevel1; break;
                case 2: ratio = kRatioLevel2; break;
                default: ratio = kRatioOther; break;
            }
            float degrees;
            if (kind == 1) {
                degrees = kDegreesKind1;
            } else if (kind == 2) {
                degrees = kDegreesKind2;
            } else {
                degrees = 0.0f;
            }
            bool accept = true;
            if (kind != 3) {
                const int32_t limit = static_cast<int32_t>(op_ftrc(degrees * ratio * kAnglesPerDegree));
                accept = angle > limit;
            }
            store<uint8_t>(frame[0], static_cast<uint8_t>(accept ? kStageAccept : 0));
            value = load<uint32_t>(owner + kOwnerHeading);
        } else {
            store<uint8_t>(frame[0], 0);
            value = load<uint32_t>(owner + kOwnerHeading);
        }
    }
    if (load<uint8_t>(frame[0]) < kNoStage) {
        store<uint32_t>(first + kFirstValue, value & 0xFFFF);
        call_game<void>(kRefreshFunction, owner, static_cast<int32_t>(load<int8_t>(frame[0])));
    }
}


namespace {

constexpr uint32_t kProbeCell = 0x0C100360;           // player_probe_cell(controller, mode, x, z): 4 on a hit
constexpr uint32_t kLerpFrac16 = 0x0C10A02A;          // math_lerp_frac16(fraction, from, to) -> float
constexpr uint32_t kRandomAbs = 0x0C10AA1C;           // rand_float_abs() -> [0, 1)

// Second player and his team record.
constexpr uint32_t kSecondFlags = 83;                 // s8: bits 0xA0 skip the random gate, bit 8 checks the hold table
constexpr uint32_t kTeamSlotA = 12, kTeamSlotB = 13;  // s8: indices into the options' 36-byte rows
constexpr uint32_t kTeamPenalty = 260;                // s8: count; lowers the chance by 5 each, above 1 gives kind 0/1
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position

// The partner (the second player's group player) and his team record.
constexpr uint32_t kMateHeading = 124;                // s16 of the partner's team record
constexpr uint32_t kMateRole = 178;                   // s8: 0 or 1 raise the chance
constexpr uint32_t kMateFlags = 180;                  // word: bit 0x10, 0x0C and 0x01 are tested
constexpr uint32_t kMateReach = 252;                  // float: below 35 counts in mode 8
constexpr uint32_t kMatePair = 628;                   // two words: records whose type byte +17 raise the chance

// Context records.
constexpr uint32_t kCtxWorld = 4, kCtxMatch = 8, kCtxOptions = 12;
constexpr uint32_t kWorldFlag14680 = 14680;           // s8: 1 rules any turn out
constexpr uint32_t kMatchPhase = 4;                   // word of the match record
constexpr uint32_t kOptionRows = 36, kOptionRowStride = 36, kOptionRowLevel = 14;   // byte per row
constexpr uint32_t kControllerSideA = 60, kControllerSideB = 61;   // s8: 3 lets the random gate run
constexpr uint32_t kGroupBonus = 956;                 // s8 of the group record: positive adds 5
constexpr uint32_t kHoldTable = 0x0C2C0248;           // word per team slot

constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // game value 9.99999941e-08
constexpr float kMinDistance = 0x1.999998p-2f;           // game value 0.399999976
constexpr float kLerpFrom = 3.0f;
constexpr float kReachLevel0 = 0x1.e66666p+1f;           // game value 3.79999995
constexpr float kReachLevel1 = 4.0f;
constexpr float kReachLevel2 = 0x1.0cccccp+2f;           // game value 4.19999981
constexpr float kReachOther = 0x1.199998p+2f;            // game value 4.39999962
constexpr float kMateReachLimit = 35.0f;
constexpr int32_t kQuarterTurn = 16383;
constexpr uint8_t kCellHit = 4;

// The chance bonus of one of the partner's pair records, by its type byte (+17).
int32_t type_bonus(uint32_t record) {
    const uint8_t type = load<uint8_t>(record + 17);
    if (type == 11 || type == 12 || type == 25) return 10;
    return type == 27 ? 20 : 0;
}

}  // namespace

// ai_turn_gate_kind @0C07C254: the kind (0..3) ai_turn_gate works with for `second` turning to his group partner.
// 0 rules the turn out: the world flag is set, the partner is nearer than 0.4 or beyond a reach that grows with the
// heading gap (lerp from 3 to a level-dependent 3.8..4.4), none of the phase conditions holds, or - unless the
// second player's flags pass at once - the level gap, the controller's side byte, the partner's flags or a random
// roll against a chance built from the partner's role, flags, pair records and the group (minus 5 per penalty)
// rule it out. Otherwise 3 or 2 (heading gap below a quarter turn or not), or 0 / 1 when the penalty count is
// above 1.
int32_t turn_gate_kind(uint32_t first, uint32_t second, ContextPointer context) {
    // r8..r13, fr14, fr15, pr and 40 bytes of locals.
    GuestFrame frame(76);
    const uint32_t ctx = context.address;
    const auto group_record = [&] {
        const int32_t partnerSlot = load<int8_t>(second + kPartnerSlotByte);
        return load<uint32_t>(ctx + kContextSlotRecords + 4 * static_cast<uint32_t>(partnerSlot));
    };
    const uint32_t controller =
        load<uint32_t>(ctx + kContextSlotRecords + 4 * static_cast<uint32_t>(load<int8_t>(second + kSlotByte)));
    const uint32_t team = load<uint32_t>(second + kOwnerOffset);
    const uint32_t optionRows = load<uint32_t>(ctx + kCtxOptions) + kOptionRows;
    const auto row_level = [&](uint32_t slotOffset) {
        const uint32_t row = static_cast<uint32_t>(load<int8_t>(team + slotOffset));
        return static_cast<int32_t>(load<uint8_t>(optionRows + kOptionRowStride * row + kOptionRowLevel));
    };
    const float levelGap = static_cast<float>(row_level(kTeamSlotA) - row_level(kTeamSlotB));
    const int8_t penalty = load<int8_t>(team + kTeamPenalty);
    const uint32_t mateIndex = load<uint32_t>(group_record() + kSlotRecordIndex);
    const uint32_t mate = load<uint32_t>(ctx + kContextIndexRecords + 4 * mateIndex);
    const uint32_t mateTeam = load<uint32_t>(mate + kOwnerOffset);
    const uint8_t cell = static_cast<uint8_t>(
        call_game<uint32_t>(kProbeCell, controller, 3u, load<float>(mate + kPlayerX), load<float>(mate + kPlayerZ)));
    const uint8_t mateRole = static_cast<uint8_t>(load<int8_t>(mateTeam + kMateRole));
    bool phaseCellA = false, phaseCellB = false, phaseOpen = false, underQuarterTurn = false;

    if (load<int8_t>(load<uint32_t>(ctx + kCtxWorld) + kWorldFlag14680) == 1) return 0;

    const float dx = load<float>(second + kPlayerX) - load<float>(mate + kPlayerX);
    const float dz = load<float>(second + kPlayerZ) - load<float>(mate + kPlayerZ);
    const float dzSquared = dz * dz;
    const float distanceSquared = dx * dx + dzSquared;
    const float distance = kMinDistanceSquared > distanceSquared ? 0.0f : std::sqrt(distanceSquared);

    const int32_t gap =
        static_cast<int16_t>(load<int16_t>(team + kOwnerHeading) - load<int16_t>(mateTeam + kMateHeading));
    const int32_t headingGap = static_cast<uint16_t>(gap >= 0 ? gap : -gap);
    float reachLevel;
    switch (load<uint8_t>(first + kFirstLevel)) {
        case 0: reachLevel = kReachLevel0; break;
        case 1: reachLevel = kReachLevel1; break;
        case 2: reachLevel = kReachLevel2; break;
        default: reachLevel = kReachOther; break;
    }
    const float reach = call_game<float>(kLerpFrac16, headingGap, kLerpFrom, reachLevel);
    if (kMinDistance > distance) return 0;
    if (distance > reach) return 0;
    if (!(headingGap >= kQuarterTurn)) underQuarterTurn = true;

    switch (load<int32_t>(load<uint32_t>(ctx + kCtxMatch) + kMatchPhase)) {
        case 2:
        case 3:
            phaseOpen = true;
            break;
        case 5:
            if ((load<uint32_t>(mateTeam + kMateFlags) & 0x10) != 0 ||
                (cell == kCellHit && (mateRole == 0 || mateRole == 1)))
                phaseCellA = true;
            break;
        case 8:
            if (cell == kCellHit && (mateRole == 0 || kMateReachLimit > load<float>(mateTeam + kMateReach)))
                phaseCellB = true;
            break;
        default:
            break;
    }
    if (!phaseCellA && !phaseCellB && !phaseOpen) return 0;

    const int32_t flags = load<int8_t>(second + kSecondFlags);
    const auto hold = [&] {
        return load<uint32_t>(kHoldTable + 4 * static_cast<uint32_t>(load<int8_t>(second + kSlotByte)));
    };
    const bool passAtOnce = (flags & 0xA0) != 0 || ((flags & 0x08) != 0 && hold() == 0);
    if (!passAtOnce) {
        if (!(1.0f > levelGap)) return 0;
        const int32_t side = load<float>(mate + kPlayerX) > 0.0f ? load<int8_t>(controller + kControllerSideA)
                                                                  : load<int8_t>(controller + kControllerSideB);
        if (side != 3) return 0;
        if ((load<uint32_t>(mateTeam + kMateFlags) & 0x0C) != 0) return 0;

        const int32_t roll = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomAbs) * 100.0f));
        int32_t chance = 0;
        const uint32_t mateFlags = load<uint32_t>(mateTeam + kMateFlags);
        if ((mateFlags & 0x10) != 0) {
            chance = 20;
        } else if ((load<uint32_t>(mateTeam + kMateFlags) & 1) != 0) {
            if (mateRole == 0) chance = 20;
            else if (mateRole == 1) chance = 10;
        }
        if (phaseCellA) chance += 10;
        if (phaseCellB) chance += mateRole != 0 ? 10 : 20;
        chance += type_bonus(load<uint32_t>(mateTeam + kMatePair));
        chance += type_bonus(load<uint32_t>(mateTeam + kMatePair + 4));
        if (load<int8_t>(group_record() + kGroupBonus) > 0) chance += 5;
        if (penalty != 0) chance -= 5 * static_cast<uint8_t>(penalty);
        const int32_t threshold = chance < 0 ? 0 : (chance > 100 ? 100 : chance);
        if (roll >= threshold) return 0;
    }
    if (underQuarterTurn) return static_cast<uint8_t>(penalty) > 1 ? 0 : 3;
    return static_cast<uint8_t>(penalty) > 1 ? 1 : 2;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07BE44, ai_turn_gate, game::player::turn_gate)
VS2_GAME_FUNCTION(0x0C07C254, ai_turn_gate_kind, game::player::turn_gate_kind)
