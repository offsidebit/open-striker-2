// The AI action pipeline: the stages that turn a chosen action of a player into the 2-byte action word the motion
// code runs (see player/action_word.h: a 10-bit object index at the top, a 5-bit mode, a side bit).
//
// Every stage takes the AI slot record (`slot`) and the player record (`player`). A player whose flag bit 1 (word
// +24) is set plays mirrored: side-dependent kinds, modes and side bits are flipped for him. The player points at
// +0xD00 to his AI record, whose signed half-word +132 is a heading compared with the slot's word +52.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordSet = 0x0C062BC0;        // util_bitfield_record_set(player, out word, record, mode) + kind
constexpr uint32_t kLowIndexPreset = 0x0C0628AE;   // ai_apply_low_index_preset(action)
constexpr uint32_t kHighIndexPreset = 0x0C062940;  // ai_apply_high_index_preset(action)
constexpr uint32_t kChooseSide = 0x0C061AC6;       // ai_pipeline_choose_side(slot, player, object, record) + 2 words

// Match context (r14).
constexpr uint32_t kContextMatch = 8;      // word: match record
constexpr uint32_t kContextPhase = 52;     // word: record whose signed half-word +16 is the match phase
constexpr uint32_t kContextObjects = 56;   // word: table of object records by object index
constexpr uint32_t kContextTeams = 76;     // words: team records by team slot
constexpr uint32_t kPhaseCode = 16;
constexpr uint32_t kMatchPlayer = 60;      // word: a player number
constexpr uint32_t kMatchPressure = 208;   // float: below 4 the special passes 907/908 are taken
constexpr uint32_t kTeamPartner = 776;     // word: number of the team's partner player

constexpr uint32_t kSlotByte47 = 47;       // signed byte: 1 allows the preset indices
constexpr uint32_t kSlotHeading = 52;      // word
constexpr uint32_t kPlayerNumber = 12;     // signed byte
constexpr uint32_t kPlayerTeamSlot = 14;   // signed byte
constexpr uint32_t kPlayerFlags = 24;      // word: bit 1 mirrors the player
constexpr uint32_t kPlayerAi = 0xD00;      // word: AI record
constexpr uint32_t kAiHeading = 132;       // signed half-word
constexpr uint32_t kObjectId = 0;          // word of an object record
constexpr uint32_t kObjectKind = 17;       // byte of an object record

constexpr uint8_t kModeBitsMask = 0xC1;    // the low byte of the action word without its mode
constexpr uint8_t kSideBit = 0x01;
constexpr int32_t kSideWindow = 5461;      // heading gap (binary angle) beyond which a side is chosen

bool mirrored(uint32_t player) { return ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0; }

// Signed heading difference from the slot to the AI record, -32768 .. 32767 (a signed 16-bit angle).
int32_t heading_offset(uint32_t slot, uint32_t ai) {
    return static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)) -
                                load<uint32_t>(slot + kSlotHeading));
}

// Replaces the object index of the action word, keeping its mode and side.
void replace_index(uint32_t action, uint32_t index) {
    store<uint16_t>(action, static_cast<uint16_t>((load<uint16_t>(action) & 0x003F) | (index << 6)));
}

void set_mode_bits(uint32_t action, uint8_t bits) {
    store<uint8_t>(action, static_cast<uint8_t>((load<uint8_t>(action) & kModeBitsMask) | bits));
}

}  // namespace

// ai_pipeline_prepare_action @0C062004: the first stage of the pipeline. Fills the two bytes at `out` - a zone
// value or code for the candidate (+0) and a flag (+1) - for the action mode `mode` (0..11), and clears the slot's
// word +180 (some codes store a signed lateral weight there). While the AI record's byte +556 is 1 and the player
// is the match record's player (or the AI record is linked, +22 == 1 with +208 set), the modes other than 1, 4, 5,
// 9, 10 and 11 just report zone 0 with the flag set.
void pipeline_prepare_action(uint32_t slot, uint32_t player, uint32_t out, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kQualifies = 0x0C062790;        // ai_candidate_qualifies(slot, player, out) -> 1
    constexpr uint32_t kSidePoint = 0x0C063534;        // ai_side_point(out x/z, slot, player)
    constexpr uint32_t kCellValue = 0x0C0E16AA;        // map_cell_lookup_value(relative heading) -> zone value
    constexpr uint32_t kZoneValueRel = 0x0C0E6E88;     // player_zone_value_rel(player, heading) -> zone value
    constexpr uint32_t kField78Inactive = 0x0C0E52A4;  // player_get_field78_inactive(ai) -> s8
    constexpr uint32_t kField78Active = 0x0C0E52C2;    // player_get_field78_active(ai) -> s8
    constexpr uint32_t kContextWorld = 4, kContextKick = 16, kContextPlayers = 196;
    constexpr uint32_t kMatchWord204 = 204;
    constexpr uint32_t kKickState = 0, kKickSide = 16, kKickTargetX = 32, kKickTargetZ = 36;
    constexpr uint32_t kKickActive = 92, kKickWord112 = 112;
    constexpr uint32_t kWorldBall = 14488, kWorldOwner = 14504, kWorldFlag14680 = 14680;
    constexpr uint32_t kTeamHeading = 100;             // half-word of a team record
    constexpr uint32_t kSlotEntry = 0, kEntryHeadingOffset = 84;
    constexpr uint32_t kSlotByte80 = 80, kSlotByte82 = 82, kSlotWeight = 180, kSlotKind = 197, kSlotByte202 = 202;
    constexpr uint32_t kSlotCode = 138;
    constexpr uint32_t kPlayerTeamSide = 15, kPlayerHeading = 44, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kAiLinked = 22, kAiByte23 = 23, kAiHeading = 52, kAiZone = 64, kAiCode = 65;
    constexpr uint32_t kAiLateral = 88, kAiWord112 = 112, kAiRating = 148, kAiByte176 = 176, kAiLinkedCount = 208;
    constexpr uint32_t kAiPointHeading = 540, kAiPointRate = 544, kAiForced = 556;
    constexpr float kMinPointRate = 0x1.999998p-3f;    // game value 0.199999988
    constexpr float kRatingForOwnPoint = 5.0f;
    constexpr float kPitchHalfX = 47.5f, kPitchHalfZ = 29.0f;
    constexpr float kNegativeZero = -0.0f;             // the original adds it to both components
    constexpr uint32_t kHalfTurnBall = 32768, kWideGap = 30719, kLateralBase = 8191;
    constexpr int8_t kCodeQualified = 5;
    const uint32_t ctx = context.address;
    GuestFrame frame(64);   // r8-r13, fr15, pr, macl and 28 bytes of locals (a point at +20)
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<int32_t>(slot + kSlotWeight, 0);
    mode &= 0xFF;

    const auto side_number = [&]() {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    };
    const auto set_flag = [&](uint8_t flag) { store<uint8_t>(out + 1, flag); };
    const auto angle_to = [&](float dx, float dz) {
        return static_cast<uint32_t>(context_angle(ctx, dx, dz)) & 0xFFFF;
    };
    // Zone value of the cell in the direction of (dx, dz), relative to the player's heading.
    const auto cell_towards = [&](float dx, float dz) {
        const uint32_t angle = angle_to(dx + kNegativeZero, dz + kNegativeZero);
        const int32_t relative = static_cast<int16_t>(angle - load<uint32_t>(player + kPlayerHeading));
        store<int8_t>(out, call_game<int8_t>(kCellValue, relative));
    };
    const auto zone_value = [&](uint32_t heading) {
        store<int8_t>(out, call_game<int8_t>(kZoneValueRel, player, heading));
    };
    const auto qualified = [&]() {
        if (call_game<int32_t>(kQualifies, slot, player, out) == 1) store<int8_t>(out, kCodeQualified);
    };

    if (load<int8_t>(ai + kAiForced) == 1) {
        const bool named = side_number() == load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchWord204) ||
                           (load<uint8_t>(ai + kAiLinked) == 1 && load<uint8_t>(ai + kAiLinkedCount) > 0);
        if (named && mode != 1 && mode != 4 && mode != 9 && mode != 10 && mode != 5 && mode != 11) {
            store<uint8_t>(out + 1, 1);
            store<uint8_t>(out, 0);
            return;
        }
    }

    int8_t code;   // the code of modes 0, 1 and 6 (and those beyond 11), settled at the end
    switch (mode) {
        case 2:
            if (kMinPointRate > load<float>(ai + kAiPointRate)) {
                store<uint8_t>(out, 0);
                set_flag(1);
                return;
            }
            zone_value(load<uint32_t>(ai + kAiPointHeading));
            set_flag(0);
            return;
        case 3:
        case 8:
        case 9:
        case 10: {
            const uint32_t offset = load<uint32_t>(load<uint32_t>(slot + kSlotEntry) + kEntryHeadingOffset);
            const uint32_t turn = mirrored(player) ? 0u - offset : offset;
            zone_value((load<uint32_t>(player + kPlayerHeading) + turn) & 0xFFFF);
            set_flag(0);
            return;
        }
        case 5: {
            const uint32_t kick = load<uint32_t>(ctx + kContextKick);
            if (load<int32_t>(kick + kKickActive) == 0 ||
                (load<int8_t>(ai + kAiCode) == 5 && load<int32_t>(kick + kKickWord112) == 0)) {
                store<int8_t>(out, load<int8_t>(ai + kAiCode));
                qualified();
                set_flag(0);
                return;
            }
            const uint32_t target = load<uint32_t>(ctx + kContextKick);
            const float dz = load<float>(target + kKickTargetZ) - load<float>(player + kPlayerZ);
            const float dx = load<float>(target + kKickTargetX) - load<float>(player + kPlayerX);
            // The original compares the constant -1 it stores as the direction's height with 0; the test always holds.
            cell_towards(dx, dz);
            qualified();
            set_flag(0);
            return;
        }
        case 11: {
            const uint32_t point = frame[20];
            call_game(kSidePoint, point, slot, player);
            const float dz = load<float>(point + 4) - load<float>(player + kPlayerZ);
            const float dx = load<float>(point) - load<float>(player + kPlayerX);
            cell_towards(dx, dz);
            set_flag(0);
            return;
        }
        case 4: {
            uint32_t heading;
            if (load<float>(ai + kAiRating) > kRatingForOwnPoint) {
                heading = load<uint32_t>(ai + kAiWord112);
            } else {
                const uint32_t ball = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
                heading = (static_cast<uint32_t>(load<int16_t>(ball + 6)) + kHalfTurnBall) & 0xFFFF;
            }
            zone_value(heading);
            set_flag(1);
            return;
        }
        case 7: return;
        case 1: {
            const uint32_t number = side_number();
            const uint32_t kick = load<uint32_t>(ctx + kContextKick);
            if (load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPlayer) == number &&
                load<uint32_t>(kick + kKickSide) == number &&
                load<int32_t>(load<uint32_t>(ctx + kContextKick) + kKickState) == 1) {
                // The player takes the kick: codes 4 and 6 count as qualified on the side the lateral weight points to.
                const int8_t aiCode = load<int8_t>(ai + kAiCode);
                const bool lateralRight = load<int32_t>(ai + kAiLateral) >= 0;
                if (aiCode == 5)
                    code = kCodeQualified;
                else if (aiCode == 4)
                    code = lateralRight ? kCodeQualified : aiCode;
                else if (aiCode == 6)
                    code = lateralRight ? aiCode : kCodeQualified;
                else
                    code = aiCode;
                break;
            }
            code = load<int8_t>(ai + kAiCode);
            if (load<int8_t>(ai + kAiByte176) != 3 || load<int8_t>(ai + kAiCode) != 5) break;
            if (load<uint8_t>(slot + kSlotKind) != 2) break;
            if (load<uint8_t>(slot + kSlotCode) != 2 && load<uint8_t>(slot + kSlotCode) != 13) break;
            const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
            const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSlot));
            if ((load<uint32_t>(ai + kAiHeading) & 0xFFFF) != load<uint16_t>(team + kTeamHeading)) break;
            const int32_t gap =
                static_cast<int16_t>(load<uint32_t>(ai + kAiHeading) - load<uint32_t>(player + kPlayerHeading));
            if ((static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF) >= kWideGap) break;
            // Facing the team's heading: code 4 or 6 by the side of the gap, and a lateral weight that shrinks as the
            // AI record's lateral value grows.
            code = gap >= 0 ? 4 : 6;
            const int32_t lateral = load<int32_t>(ai + kAiLateral);
            const int32_t sign = lateral >= 0 ? 1 : -1;
            const int32_t magnitude =
                static_cast<int32_t>(static_cast<uint32_t>(lateral >= 0 ? lateral : -lateral) & 0xFFFF);
            store<int32_t>(slot + kSlotWeight, static_cast<int32_t>(static_cast<uint32_t>(kLateralBase - magnitude) *
                                                                    static_cast<uint32_t>(sign)));
            break;
        }
        default: {
            // The AI record's zone, cleared while the ball's owner of the player's side is out of the central area in
            // the phases the world flag or the AI record's field 78 mark with 9.
            code = load<int8_t>(ai + kAiZone);
            if (load<uint8_t>(ai + kAiByte23) != 1 || load<int8_t>(ai + kAiCode) != 0) break;
            const uint32_t world = load<uint32_t>(ctx + kContextWorld);
            if (load<int32_t>(world + kWorldOwner) == -2) break;
            const uint32_t ownerNumber = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwner);
            const uint32_t owner = load<uint32_t>(ctx + kContextPlayers + 4 * ownerNumber);
            if (load<int8_t>(owner + kPlayerTeamSlot) != load<int8_t>(player + kPlayerTeamSide)) break;
            const bool marked = load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldFlag14680) == 1 ||
                                call_game<int8_t>(kField78Inactive, ai) == 9 ||
                                call_game<int8_t>(kField78Active, ai) == 9;
            if (!marked) break;
            if (std::fabs(load<float>(player + kPlayerX)) > kPitchHalfX ||
                std::fabs(load<float>(player + kPlayerZ)) > kPitchHalfZ) {
                code = 0;
            }
            break;
        }
    }

    const bool open = code == 0 && (load<uint8_t>(slot + kSlotByte202) == 1 || load<int8_t>(slot + kSlotByte82) == 0);
    store<uint8_t>(out + 1, open ? 1 : 0);
    if (load<int8_t>(slot + kSlotByte80) != 0 && code == 0)
        store<int8_t>(out, load<int8_t>(slot + kSlotByte80));
    else
        store<int8_t>(out, code);
}

// The side bit for an action on `object` (ai_pipeline_choose_side @0C061AC6). The object's kind (bits 19..22 of
// its word +24) decides how: most kinds compare a heading towards a point - the kick record's target while it is
// active (+92 == 1), else a point of the player's AI record or of the pitch - with the slot's or the player's own
// heading, and take the side the point lies on. Kind 3 compares two half-words of the control record, kind 5 asks
// the slot comparison, and ids no rule covers keep the candidate's side (flipped for a mirrored player). Returns
// 0 or 1.
int32_t pipeline_choose_side(uint32_t slot, uint32_t player, uint32_t object, uint32_t record, ContextPointer context) {
    constexpr uint32_t kKindField = 0x1304;   // bits 19..22 of the object's word +24
    constexpr uint32_t kObjectFlags = 24;
    constexpr uint32_t kObjectTrackRate = 88, kObjectTrackLength = 116;   // floats
    constexpr uint32_t kObjectSideCode = 100;  // word: index into kSideCodes
    constexpr uint32_t kSideCodes = 0x0C192B34; // byte per side code: 1 or 2 names the side that faces the point
    constexpr uint32_t kSlotEntry = 0;          // word: entry whose word +84 is a heading offset
    constexpr uint32_t kEntryHeadingOffset = 84;
    constexpr uint32_t kRecordTime = 4;         // u16 of the record the dispatch handed over
    constexpr uint32_t kPlayerHeading = 44;     // word
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kPlayerDistance = 1184, kPlayerExtra = 1192;
    constexpr uint32_t kAiPointHeading = 244;   // signed half-word of the AI record
    constexpr uint32_t kContextWorld = 4, kContextKick = 16, kContextControl = 24;
    constexpr uint32_t kKickTargetX = 32, kKickTargetZ = 36, kKickWord84 = 84, kKickActive = 92;
    constexpr uint32_t kControlAngleA = 60, kControlAngleB = 62;   // signed half-words
    constexpr uint32_t kWorldBall = 14488;      // word: ball record, signed half-word +6 a heading
    constexpr uint32_t kTrackPoint = 0x0C071E08;    // match_track_point(world, entry, out x/z)
    constexpr uint32_t kRatioRoundUp = 0x0C109E6A;  // ratio_round_up(a, b) -> a / b rounded up
    constexpr uint32_t kBlendCompare = 0x0C067C40;  // match_blend_and_compare_slots(slot, player) -> u8
    constexpr float kGoalLineX = 52.375f;
    constexpr float kPostZ = 0x1.E47AE0p+1f;        // game value 3.78499985
    constexpr float kClampZ = 0x1.D47AE0p+1f;       // game value 3.65999985
    constexpr float kNegativeZero = -0.0f;          // the original adds it to both components
    constexpr uint32_t kQuarterTurn = 16384;
    const uint32_t ctx = context.address;
    const uint32_t mirroredSide = stack_argument(0);
    const uint32_t candidate = stack_argument(1);
    GuestFrame frame(72);   // r8, r10-r13, fr13-fr15, pr and 36 bytes of locals (the tracked point at +28)

    const auto angle_to = [&](float dx, float dz) {
        return static_cast<uint32_t>(context_angle(ctx, dx, dz)) & 0xFFFF;
    };
    const auto kick = [&]() { return load<uint32_t>(ctx + kContextKick); };
    const auto kick_active = [&]() { return load<int32_t>(kick() + kKickActive) == 1; };
    const auto angle_to_kick = [&]() {
        const uint32_t target = kick();
        const float dz = load<float>(target + kKickTargetZ) - load<float>(player + kPlayerZ);
        const float dx = load<float>(target + kKickTargetX) - load<float>(player + kPlayerX);
        return angle_to(dx, dz);
    };
    const auto signed16 = [](uint32_t value) { return static_cast<int32_t>(static_cast<int16_t>(value)); };
    // Heading towards the kick target (or the AI record's point) relative to the slot's heading, read afterwards.
    const auto kick_bearing = [&]() {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        if (kick_active()) {
            const uint32_t angle = angle_to_kick();
            return signed16(angle - load<uint32_t>(slot + kSlotHeading));
        }
        return signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiPointHeading)) -
                        load<uint32_t>(slot + kSlotHeading));
    };
    const auto magnitude16 = [](int32_t value) { return static_cast<uint32_t>(value >= 0 ? value : -value) & 0xFFFF; };
    const bool firstSlot = load<int8_t>(player + kPlayerTeamSlot) == 0;

    const uint32_t kind = bitfield_extract_u32(object + kObjectFlags, kKindField);
    const int32_t id = load<int32_t>(object + kObjectId);
    if (kind == 2) {
        if (id == 286 || id == 158 || id == 159) {
            const uint32_t ai = load<uint32_t>(player + kPlayerAi);
            const uint32_t heading = load<uint32_t>(slot + kSlotHeading);
            int32_t bearing;
            if (kick_active())
                bearing = signed16(angle_to_kick() - heading);
            else
                bearing = signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiPointHeading)) - heading);
            return bearing >= 0 ? 1 : 0;
        }
        const uint8_t objectKind = load<uint8_t>(object + kObjectKind);
        bool ahead;   // the point lies on the non-negative side of the heading
        if (load<int32_t>(kick() + kKickWord84) != 0 && (objectKind == 28 || objectKind == 61)) {
            ahead = load<int32_t>(kick() + kKickWord84) == 1;
        } else {
            // The point the object's track reaches when the player gets there: both parts of the way in whole
            // track units, rounded up.
            const float rate = load<float>(object + kObjectTrackRate);
            const float mode =
                static_cast<float>(static_cast<int32_t>(bitfield_extract_s16(candidate, kActionModeField) & 0xFFFF));
            const float length = load<float>(object + kObjectTrackLength) - mode;
            const int32_t lead = call_game<int32_t>(kRatioRoundUp, length, rate);
            const float extra = load<float>(player + kPlayerExtra);
            const float time = static_cast<float>(static_cast<int32_t>(load<uint16_t>(record + kRecordTime)));
            const int32_t rest = call_game<int32_t>(kRatioRoundUp, time - load<float>(player + kPlayerDistance), extra);
            const uint32_t point = frame[28];
            call_game(kTrackPoint, load<uint32_t>(ctx + kContextWorld), static_cast<uint32_t>(lead + rest), point);

            const uint32_t offset = load<uint32_t>(load<uint32_t>(slot + kSlotEntry) + kEntryHeadingOffset);
            const uint32_t heading =
                (load<uint32_t>(player + kPlayerHeading) + (mirrored(player) ? 0u - offset : offset)) & 0xFFFF;
            const float dx = load<float>(point) - load<float>(player + kPlayerX);
            const float dz = load<float>(point + 4) - load<float>(player + kPlayerZ);
            // The original compares the constant -1 it stores as the point's height with 0; the test always holds.
            ahead = signed16(angle_to(dx + kNegativeZero, dz + kNegativeZero) - heading) >= 0;
        }
        const uint8_t sideCode = load<uint8_t>(kSideCodes + load<uint32_t>(object + kObjectSideCode));
        return sideCode == (ahead ? 2 : 1) ? 1 : 0;
    }
    if (kind == 3) {
        const uint32_t control = load<uint32_t>(ctx + kContextControl);
        const int32_t gap = signed16(static_cast<uint32_t>(load<int16_t>(control + kControlAngleA)) -
                                     static_cast<uint32_t>(load<int16_t>(control + kControlAngleB)));
        return gap >= 0 ? 0 : 1;
    }
    if (kind == 6) {
        // Heading towards the near post of the goal the player attacks.
        const float z = load<float>(player + kPlayerZ);
        const float postZ = z > 0.0f ? kPostZ : -kPostZ;
        const float goalX = firstSlot ? kGoalLineX : -kGoalLineX;
        const float dz = postZ - z;
        const uint32_t angle = angle_to(goalX - load<float>(player + kPlayerX), dz);
        return signed16(angle - load<uint32_t>(player + kPlayerHeading)) >= 0 ? 1 : 0;
    }
    if (kind == 5) return call_game<uint8_t>(kBlendCompare, slot, player) != 0 ? 1 : 0;
    if (kind == 4) {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        if (id == 263) {
            const uint32_t ball = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall);
            return (magnitude16(load<int16_t>(ball + 6)) >= kQuarterTurn) == firstSlot ? 1 : 0;
        }
        if (id == 276 || id == 277 || id == 901 || id == 902 || id == 903 || id == 275) {
            const int32_t heading = signed16(load<uint32_t>(slot + kSlotHeading));
            return (magnitude16(heading) > kQuarterTurn) == !firstSlot ? 1 : 0;
        }
        if (id == 897 || id == 898 || id == 899 || id == 282 || id == 283 || id == 284) {
            int32_t bearing;
            if (kick_active()) {
                // Towards the kick target with its z kept between the posts.
                float targetZ = load<float>(kick() + kKickTargetZ);
                if (targetZ > kClampZ) targetZ = kClampZ;
                if (-kClampZ > targetZ) targetZ = -kClampZ;
                const float dz = targetZ - load<float>(player + kPlayerZ);
                const float dx = load<float>(kick() + kKickTargetX) - load<float>(player + kPlayerX);
                bearing = signed16(angle_to(dx, dz) - load<uint32_t>(slot + kSlotHeading));
            } else {
                bearing = signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiPointHeading)) -
                                   load<uint32_t>(slot + kSlotHeading));
            }
            return bearing >= 0 ? 1 : 0;
        }
        return kick_bearing() >= 0 ? 1 : 0;
    }
    if (id == 900 || id == 904 || id == 905 || id == 282) return kick_bearing() >= 0 ? 1 : 0;
    if (id == 280 || id == 278 || id == 281) return kick_bearing() >= 0 ? 0 : 1;
    const uint32_t side = static_cast<uint32_t>(load<int8_t>(candidate)) & 1;
    if (mirroredSide == 0) return static_cast<int32_t>(side);
    return side == 0 ? 1 : 0;
}

// ai_pipeline_resolve_action_word @0C0616AE: fills the action word at `action` from the candidate the record set
// builds for `record` and the two choice bytes the caller passes by address on the stack (a kind, mirrored as
// 10 - kind for kinds above 1, and a mode). The candidate's index is copied; its mode and side are copied, mirrored
// or chosen per index (4 and 5 pick fixed modes, 196 and 201 the side from the heading gap, objects of kind 23 and
// ids 382..386 apply the index presets, the others ask kChooseSide). Some resulting indices are then specialised:
// 66 and 351 become 360/361 and 362/363 by the heading gap, 196 and 201 the partner passes 907 and 908 under low
// pressure, and 378..386 become 0 in phases 12 and 23.
void pipeline_resolve_action_word(uint32_t slot, uint32_t player, uint32_t action, uint32_t record,
                                  ContextPointer context) {
    constexpr uint32_t kIndexMode4 = 4, kIndexMode5 = 5, kIndexPartnerA = 196, kIndexPartnerB = 201;
    constexpr uint32_t kKindPreset = 23;
    constexpr int32_t kFirstHighPreset = 382, kLastHighPreset = 386;
    constexpr uint32_t kMirroredMode = 2;
    constexpr uint8_t kModeBits2 = 0x04, kModeBits15 = 0x1E, kModeBits17 = 0x22;
    const uint32_t ctx = context.address;
    const uint32_t choice = stack_argument(0);  // two signed bytes: kind and mode
    GuestFrame frame(36);   // r9-r13, pr and three local words: the record, the AI record and the candidate
    const uint32_t candidate = frame[8];
    store<uint32_t>(frame[0], record);
    const bool flip = mirrored(player);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<uint32_t>(frame[4], ai);

    int32_t kind = load<int8_t>(choice);
    if (flip && kind != 0 && kind != 1) kind = 10 - kind;
    {
        PushedWords pushed{static_cast<uint32_t>(kind)};
        call_game(kRecordSet, player, candidate, load<uint32_t>(frame[0]),
                  static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(choice + 1))));
    }

    const uint32_t index = bitfield_extract_s16(candidate, kActionIndexField);
    const uint32_t object = load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * index);
    bitfield_store_u16(action, kActionIndexField, index);

    const auto copy_mode = [&]() {
        bitfield_store_u16(action, kActionModeField, bitfield_extract_s16(candidate, kActionModeField));
    };
    const auto copy_side = [&]() {
        bitfield_store_u16(action, kActionSideField, static_cast<uint32_t>(load<int8_t>(candidate)) & kSideBit);
    };
    const auto flip_side = [&]() {
        bitfield_store_u16(action, kActionSideField, (load<int8_t>(candidate) & kSideBit) == 0 ? 1u : 0u);
    };
    const auto preset_side = [&](uint32_t preset) {
        call_game(preset, action);
        if (flip)
            flip_side();
        else
            copy_side();
    };

    if (index == kIndexMode4 || index == kIndexMode5) {
        store<uint8_t>(action, static_cast<uint8_t>(load<uint8_t>(action) & ~kSideBit));
        if (!flip) {
            copy_mode();
        } else if (bitfield_extract_s16(candidate, kActionModeField) == kMirroredMode) {
            set_mode_bits(action, index == kIndexMode4 ? kModeBits17 : kModeBits15);
        } else {
            set_mode_bits(action, kModeBits2);
        }
    } else if (index == kIndexPartnerA || index == kIndexPartnerB) {
        if ((heading_offset(slot, load<uint32_t>(frame[4])) >= 0) == flip)
            copy_side();
        else
            flip_side();
    } else if (load<int8_t>(slot + kSlotByte47) == 1 && load<uint8_t>(object + kObjectKind) == kKindPreset) {
        preset_side(kLowIndexPreset);
    } else if (load<int8_t>(slot + kSlotByte47) == 1 && load<int32_t>(object + kObjectId) >= kFirstHighPreset &&
               load<int32_t>(object + kObjectId) <= kLastHighPreset) {
        preset_side(kHighIndexPreset);
    } else {
        copy_mode();
        uint32_t side;
        {
            PushedWords pushed{candidate, flip ? 1u : 0u};
            side = call_game<uint32_t>(kChooseSide, slot, player, object, load<uint32_t>(frame[0]));
        }
        bitfield_store_u16(action, kActionSideField, side);
    }

    const auto choose_by_gap = [&](uint32_t base) {
        const int32_t gap = heading_offset(slot, load<uint32_t>(player + kPlayerAi));
        bool towards;
        if (gap > kSideWindow)
            towards = true;
        else if (gap >= -kSideWindow)
            return;
        else
            towards = false;
        const bool sideSet = (load<int8_t>(action) & kSideBit) != 0;
        replace_index(action, sideSet == towards ? base + 1 : base);
    };
    const auto partner_pass = [&](uint32_t passIndex) {
        constexpr float kLowPressure = 4.0f;
        const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
        const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSlot));
        if (load<uint32_t>(team + kTeamPartner) !=
            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)))) {
            return;
        }
        if (kLowPressure > load<float>(load<uint32_t>(ctx + kContextMatch) + kMatchPressure)) {
            replace_index(action, passIndex);
        }
    };

    const uint32_t result = bitfield_extract_s16(action, kActionIndexField);
    if (result == 66) {
        if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber))) ==
            load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPlayer)) {
            return;
        }
        choose_by_gap(360);
    } else if (result == 351) {
        choose_by_gap(362);
    } else if (result == 42) {
        return;
    } else if (result == kIndexPartnerA) {
        partner_pass(907);
    } else if (result == kIndexPartnerB) {
        partner_pass(908);
    } else if (result >= 378 && result <= 386) {
        const int16_t phase = load<int16_t>(load<uint32_t>(ctx + kContextPhase) + kPhaseCode);
        if (phase == 12 || phase == 23) replace_index(action, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C062004, ai_pipeline_prepare_action, game::player::pipeline_prepare_action)
VS2_GAME_FUNCTION(0x0C061AC6, ai_pipeline_choose_side, game::player::pipeline_choose_side)
VS2_GAME_FUNCTION(0x0C0616AE, ai_pipeline_resolve_action_word, game::player::pipeline_resolve_action_word)
