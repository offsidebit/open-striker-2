// Where across the goal mouth a shot is aimed. A team record keeps the two post sides of the goal it attacks (floats
// +64 / +68, signed unit values) and the goal line's x (+752); 3.66 is half the goal's width.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {

// Chooses the shot's lateral aim (the action record's float +36) for `player`: inside the post that is angularly
// farther from the defending keeper (the first player listed by the other team) - at random when the two posts are
// within 5461 (30 degrees) of each other - plus a spread that grows with the player's z (0.4 per 34 units, or from
// 0.1 to 0.4 as |x| falls from 52.5 to 31.07). For the record kinds 1..6 and 10, when the AI's +252 exceeds 18, the
// team's side bytes +58/+59 (picked by whether the player's z is past a post's 3.318 line) can move the first post's
// aim (side byte 0) or else the second post's (side byte 1) to that line plus 0.3 times the other post's side.
void shot_choose_aim(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 44;  // four registers, fr15, fr14, fr13, the return address and three locals
    constexpr uint32_t kLocalFirstPost = 0, kLocalSecondPost = 4, kLocalAi = 8;
    constexpr uint32_t kPlayerTeam = 14, kPlayerOtherTeam = 15;  // s8
    constexpr uint32_t kPlayerAi = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kTeamFirstPost = 64, kTeamSecondPost = 68, kTeamGoalLine = 752;  // floats
    constexpr uint32_t kTeamFirstListed = 4;                  // word: player number (the keeper)
    constexpr uint32_t kTeamSideA = 58, kTeamSideB = 59;      // s8
    constexpr uint32_t kRecordKind = 88;                      // u8
    constexpr uint32_t kRecordAim = 36;                       // float
    constexpr uint32_t kAiReach = 252;                        // float
    constexpr uint32_t kContextPlayers = 196;
    constexpr uint32_t kCloseAngles = 5461;
    constexpr uint32_t kRandomAbs = 0x0C10AA1C;               // rand_float_abs() -> 0..1
    const float kHalfGoalWidth = float_from_bits(0x406A3D70);   // 3.66
    const float kAimInsidePost = float_from_bits(0x401C28F5);   // 2.44: the aim's distance from the centre
    const float kOutward = float_from_bits(0x3E999999);         // 0.3
    const float kWideX = float_from_bits(0x41F88F5C);           // 31.07
    const float kPitchHalfLength = 52.5f;
    const float kSpreadRange = float_from_bits(0x41AB70A4);     // 21.43
    const float kSpreadMin = float_from_bits(0x3DCCCCCC);       // 0.1
    const float kSpreadCentral = float_from_bits(0x3ECCCCCC);   // 0.4
    const float kSpreadZScale = 34.0f;
    const float kReachNeeded = 18.0f;
    const float kPostLine = float_from_bits(0x4054562D);        // 3.31776
    const float kHalf = 0.5f;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);

    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));
    store<uint32_t>(frame[kLocalAi], load<uint32_t>(player + kPlayerAi));
    const uint32_t otherTeam = ctx.team(load<int8_t>(player + kPlayerOtherTeam));
    const uint32_t keeper =
        load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(otherTeam + kTeamFirstListed));
    auto angle_to = [&](float dx, float dz) {
        const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
        return static_cast<uint32_t>(static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz)));
    };
    {
        const float postZ = load<float>(team + kTeamFirstPost) * kHalfGoalWidth;
        const float dz = postZ - load<float>(player + kPlayerZ);
        const float dx = load<float>(team + kTeamGoalLine) - load<float>(player + kPlayerX);
        store<uint32_t>(frame[kLocalFirstPost], angle_to(dx, dz));
    }
    {
        const float postZ = load<float>(team + kTeamSecondPost) * kHalfGoalWidth;
        const float dz = postZ - load<float>(player + kPlayerZ);
        const float dx = load<float>(team + kTeamGoalLine) - load<float>(player + kPlayerX);
        store<uint32_t>(frame[kLocalSecondPost], angle_to(dx, dz));
    }
    const float keeperDz = load<float>(keeper + kPlayerZ) - load<float>(player + kPlayerZ);
    const float keeperDx = load<float>(keeper + kPlayerX) - load<float>(player + kPlayerX);
    const uint32_t keeperAngle = angle_to(keeperDx, keeperDz);
    const int32_t firstGap = static_cast<int16_t>(load<uint32_t>(frame[kLocalFirstPost]) - keeperAngle);
    const int32_t secondGap = static_cast<int16_t>(load<uint32_t>(frame[kLocalSecondPost]) - keeperAngle);
    float secondAim = load<float>(team + kTeamSecondPost) * kAimInsidePost;
    float firstAim = load<float>(team + kTeamFirstPost) * kAimInsidePost;

    float spread;
    if (std::fabs(load<float>(player + kPlayerX)) > kWideX) {
        const float depth = (-std::fabs(load<float>(player + kPlayerX)) + kPitchHalfLength) / kSpreadRange;
        spread = kOutward * depth + kSpreadMin;
    } else {
        spread = kSpreadCentral;
    }
    spread *= load<float>(player + kPlayerZ) / kSpreadZScale;

    const uint8_t kind = load<uint8_t>(record + kRecordKind);
    const bool shootingKind = kind == 1 || kind == 2 || kind == 3 || kind == 4 || kind == 5 || kind == 6 || kind == 10;
    if (shootingKind && load<float>(load<uint32_t>(frame[kLocalAi]) + kAiReach) > kReachNeeded) {
        const float firstLine = load<float>(team + kTeamFirstPost) * kPostLine;
        const float secondLine = load<float>(team + kTeamSecondPost) * kPostLine;
        const auto side_byte = [&](float line) {
            return load<float>(player + kPlayerZ) > line ? load<int8_t>(team + kTeamSideA)
                                                         : load<int8_t>(team + kTeamSideB);
        };
        if (side_byte(firstLine) == 0) {
            firstAim = kOutward * load<float>(team + kTeamSecondPost) + firstLine;
        } else if (side_byte(secondLine) == 1) {
            secondAim = kOutward * load<float>(team + kTeamFirstPost) + secondLine;
        }
    }

    const int32_t between = static_cast<int16_t>(static_cast<uint32_t>(secondGap) - static_cast<uint32_t>(firstGap));
    const uint32_t separation =
        static_cast<uint16_t>(between >= 0 ? static_cast<uint32_t>(between) : 0u - static_cast<uint32_t>(between));
    float aim;
    if (separation > kCloseAngles) {
        aim = firstGap >= secondGap ? firstAim : secondAim;
    } else {
        aim = kHalf > call_game<float>(kRandomAbs) ? firstAim : secondAim;
    }
    store<float>(record + kRecordAim, aim + spread);
}

namespace {

constexpr uint32_t kClassifyPoseFlags = 0x0C0E16C0;  // player_classify_pose_flags(side, &limit) -> cell, 0 none
constexpr uint32_t kCellLookupValue = 0x0C0E16AA;    // map_cell_lookup_value(coordinate) -> cell
constexpr uint32_t kTanU16 = 0x0C027970;             // math_tan_u16(angle) -> tangent
constexpr uint32_t kPostAimRoutine = 0x0C0F602E;     // shot_post_aim(player, kind, &aim) -> 1 when written

constexpr uint32_t kAimPlayerTeam = 14;               // s8
constexpr uint32_t kAimPlayerAi = 3328;
constexpr uint32_t kAimPlayerX = 1136, kAimPlayerZ = 1144;  // floats
constexpr uint32_t kAimTeamFirstPost = 64, kAimTeamSecondPost = 68;  // floats: post sides
constexpr uint32_t kAimTeamSideA = 58, kAimTeamSideB = 59;          // s8
constexpr uint32_t kAimTeamDirection = 72;            // float
constexpr uint32_t kAimTeamHeading = 88;              // s16: the team's reference angle
constexpr uint32_t kAimRecordTarget = 32;             // float: x of the shot's target line
constexpr uint32_t kAimRecord = 36;                   // float: the lateral aim

}  // namespace

// The lateral aim a shot of `kind` takes at one of the posts, written to `out` (returns 1), or 0 when the player's
// pose cell (player_classify_pose_flags, or for kinds other than 6 the map cell at the returned limit relative to
// the team's heading +88) is not allowed for the kind (bit cell - 1 of the mask byte at 0C16E848). The aim is the
// post side (+64 first, +68 second) times 3.318 plus an offset that depends on the kind and the player's position;
// the 8-byte row of the kind at 0C16E810 (entry cell - 1) gives per cell which post (by the side bytes +58/+59 and the distances
// 41.07, 47.56 and 3.66), a fixed value (0.3, 0.4, 0.45, 0) or a post side times 3.118 is written; other codes
// write nothing.
int32_t shot_post_aim(uint32_t player, uint32_t kind, uint32_t out, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;  // r9..r13, fr15, pr and the limit
    constexpr uint32_t kLocalLimit = 0;
    constexpr uint32_t kKindMasks = 0x0C16E848;  // byte per kind: allowed cells
    constexpr uint32_t kAimCodes = 0x0C16E810;  // 8 bytes per kind: aim code per cell
    constexpr uint32_t kKindNoLookup = 6;
    const float kNearPost = float_from_bits(0x3E69A2C6);  // 0.22816
    const float kFarPost = float_from_bits(0x3E469727);  // 0.193936
    const float kInsidePost = float_from_bits(0x3DE9A2C6);  // 0.11408
    const float kAreaEdge = float_from_bits(0x421047AE);  // 36.07
    const float kWideX = float_from_bits(0x41F88F5C);  // 31.07
    const float kMiddleX = float_from_bits(0x417BFFFF);  // 15.749999
    const float kWideZ = float_from_bits(0x41119999);  // 9.1
    const float kPostLine = float_from_bits(0x4054562D);  // 3.31776
    const float kPostLineInner = float_from_bits(0x40478960);  // 3.11776
    const float kBoxX = float_from_bits(0x422447AE);  // 41.07
    const float kGoalX = float_from_bits(0x423E3D70);  // 47.56
    const float kHalfGoalWidth = float_from_bits(0x406A3D70);  // 3.66
    const float kFixedA = float_from_bits(0x3E999999);  // 0.3
    const float kFixedB = float_from_bits(0x3ECCCCCC);  // 0.4
    const float kFixedC = float_from_bits(0x3EE66666);  // 0.45

    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kAimPlayerTeam));
    const uint32_t kindIndex = kind & 0xFF;
    const GuestFrame frame(kFrameBytes);
    uint32_t cell = call_game<uint32_t>(kClassifyPoseFlags, static_cast<int32_t>(load<int8_t>(player + kAimPlayerTeam)),
                                        frame[kLocalLimit]);
    if ((cell & 0xFF) == 0) return 0;
    if (kindIndex != kKindNoLookup) {
        const uint32_t relative =
            load<uint32_t>(frame[kLocalLimit]) - static_cast<uint32_t>(load<int16_t>(team + kAimTeamHeading));
        cell = call_game<uint32_t>(kCellLookupValue, static_cast<int32_t>(static_cast<int16_t>(relative)));
    }
    const uint32_t entry = (cell - 1) & 0xFF;  // cells 1..8 are entries 0..7
    const uint32_t mask = load<uint8_t>(kKindMasks + kindIndex);
    if ((mask & (1u << (entry & 0x1F))) == 0) return 0;

    const auto abs_x = [player] { return std::fabs(load<float>(player + kAimPlayerX)); };
    const auto abs_z = [player] { return std::fabs(load<float>(player + kAimPlayerZ)); };
    float offset;
    switch (kindIndex) {
        case 5: offset = kNearPost; break;
        case 0: {
            const float x = abs_x();
            if (x > kAreaEdge)
                offset = kFarPost;
            else if (x > kWideX)
                offset = kNearPost;
            else if (!(abs_x() > kMiddleX))
                offset = kNearPost;
            else if (kWideZ > abs_z())
                offset = -kInsidePost;
            else
                offset = -kNearPost;
            break;
        }
        case 1:
        case 2:
            if (!(kWideZ > abs_z()))
                offset = -kInsidePost;
            else if (abs_x() > kAreaEdge)
                offset = kInsidePost;
            else
                offset = 0.0f;
            break;
        default: offset = 0.0f; break;
    }

    const float secondPost = load<float>(team + kAimTeamSecondPost);
    const float firstPost = load<float>(team + kAimTeamFirstPost);
    const float secondAim = secondPost * kPostLine + secondPost * offset;
    const float firstAim = firstPost * kPostLine + firstPost * offset;
    const auto side_byte = [player, team] {
        return load<float>(player + kAimPlayerZ) > 0.0f ? load<int8_t>(team + kAimTeamSideA)
                                                        : load<int8_t>(team + kAimTeamSideB);
    };
    // A post side of the player's team (re-read through the context) times 3.118.
    const auto post_side = [player, context, kPostLineInner](uint32_t post) {
        const uint32_t own = MatchContext(context).team(load<int8_t>(player + kAimPlayerTeam));
        return load<float>(own + post) * kPostLineInner;
    };

    switch (load<uint8_t>(kAimCodes + 8 * kindIndex + entry)) {
        case 1: store<float>(out, side_byte() != 0 ? secondAim : abs_x() > kBoxX ? firstAim : secondAim); break;
        case 2: store<float>(out, side_byte() != 1 ? firstAim : !(abs_x() > kBoxX) ? firstAim : secondAim); break;
        case 5: store<float>(out, firstAim); break;
        case 6: store<float>(out, secondAim); break;
        case 7: {
            float aim;
            if (side_byte() != 0)
                aim = secondAim;
            else if (abs_x() > kGoalX)
                aim = firstAim;
            else if (!(abs_z() > kHalfGoalWidth))
                aim = secondAim;
            else if (!(abs_x() > kBoxX))
                aim = secondAim;
            else
                aim = firstAim;
            store<float>(out, aim);
            break;
        }
        case 8: {
            float aim;
            if (side_byte() != 1)
                aim = firstAim;
            else if (abs_x() > kGoalX)
                aim = secondAim;
            else if (!(abs_z() > kHalfGoalWidth))
                aim = firstAim;
            else if (!(abs_x() > kBoxX))
                aim = firstAim;
            else
                aim = secondAim;
            store<float>(out, aim);
            break;
        }
        case 9: store<float>(out, kFixedA); break;
        case 10: store<float>(out, kFixedB); break;
        case 11: store<float>(out, kFixedC); break;
        case 13: store<float>(out, post_side(kAimTeamSecondPost)); break;
        case 12: store<float>(out, post_side(kAimTeamFirstPost)); break;
        case 14: store<float>(out, 0.0f); break;
        default: break;
    }
    return 1;
}

// Adjusts the shot's lateral aim (the record's float +36) for `player`. Normally the aim is where the line through
// the player at the AI's heading (+680, plus or minus the target's +136 by the mirror byte +849) meets the target
// line x (+32) - or 68 times a post side when that heading is straight - scaled by 3.785 / (depth + 3.785) with a
// depth that grows from 12 beyond |x| = 21.07; then, by how far the AI's facing (+640) is turned from the team's
// heading (+88), shot_post_aim may replace it (kinds 0..2 when the aim is inside the posts) or it is scaled by 0.95 to
// 1.1 (or by shot_post_aim's value, kinds 3/4, when the turn exceeds 7281). With the world's flag +14680 set the aim
// is shot_post_aim's kind 5 or the player's z clamped to +-3.018. Finally a drift of the team's direction times 0.2
// times the sine of the facing relative to the AI's +244 (to the team's heading in the flagged case) is taken off.
void shot_adjust_aim(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 52;  // r9..r13, fr14, fr15, pr and 20 bytes of locals
    constexpr uint32_t kLocalAim = 0;
    constexpr uint32_t kAiTarget = 632;  // word: a record whose word +136 is an angle
    constexpr uint32_t kTargetAngle = 136;
    constexpr uint32_t kAiMirror = 849;  // s8
    constexpr uint32_t kAiHeading = 680, kAiFacing = 640, kAiReference = 244;  // s16
    constexpr uint32_t kWorldFlag = 14680;  // s8
    constexpr uint32_t kKindInside = 0, kKindLeft = 1, kKindRight = 2, kKindTurnLeft = 3, kKindTurnRight = 4;
    constexpr uint32_t kKindFlagged = 5;
    constexpr uint32_t kTurnNarrow = 5461, kTurnWide = 7281;
    const float kDrift = float_from_bits(0x3E4CCCCC);  // 0.2
    const float kStraightReach = 68.0f;
    const float kNearDepth = 12.0f;
    const float kDepthStart = float_from_bits(0x41A88F5C);  // 21.07
    const float kDepthStartNeg = float_from_bits(0xC1A88F5C);  // -21.07
    const float kDepthRise = 22.0f;
    const float kDepthRange = float_from_bits(0x41FB70A4);  // 31.43
    const float kPostOffset = float_from_bits(0x40723D70);  // 3.785
    const float kCloseZ = float_from_bits(0x401C28F5);  // 2.44
    const float kPostZ = float_from_bits(0x4054562D);  // 3.31776
    const float kScaleClose = float_from_bits(0x3F733333);  // 0.95
    const float kScaleFar = float_from_bits(0x3F866666);  // 1.05
    const float kScaleAway = float_from_bits(0x3F8CCCCC);  // 1.1
    const float kClampZ = float_from_bits(0x404122F9);  // 3.01776
    const float kClampZNeg = float_from_bits(0xC04122F9);

    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kAimPlayerAi);
    const uint32_t team = ctx.team(load<int8_t>(player + kAimPlayerTeam));
    const uint32_t target = load<uint32_t>(ai + kAiTarget);
    const GuestFrame frame(kFrameBytes);
    store<float>(frame[kLocalAim], 0.0f);
    const auto post_aim = [&](uint32_t kind) {
        return call_game<int32_t>(kPostAimRoutine, player, kind, frame[kLocalAim]) == 1;
    };
    const auto aim = [record] { return load<float>(record + kAimRecord); };
    const auto set_aim = [record](float value) { store<float>(record + kAimRecord, value); };
    // Takes off the drift for the facing relative to the halfword at `reference`.
    const auto take_drift = [&](uint32_t reference) {
        const int32_t relative = static_cast<int16_t>(load<int16_t>(ai + kAiFacing) - load<int16_t>(reference));
        const float scaled = load<float>(team + kAimTeamDirection) * kDrift;
        const float sine = math::fsca_sin_cos(static_cast<uint16_t>(relative)).sin;
        set_aim(aim() + -(sine * scaled));
    };

    if (load<int8_t>(ctx.world() + kWorldFlag) != 0) {
        float value;
        if (post_aim(kKindFlagged)) {
            value = load<float>(frame[kLocalAim]);
        } else if (kClampZNeg > load<float>(player + kAimPlayerZ)) {
            value = kClampZNeg;
        } else if (load<float>(player + kAimPlayerZ) > kClampZ) {
            value = kClampZ;
        } else {
            value = load<float>(player + kAimPlayerZ);
        }
        set_aim(value);
        take_drift(team + kAimTeamHeading);
        return;
    }

    uint32_t angle = load<uint32_t>(target + kTargetAngle);
    if (load<int8_t>(ai + kAiMirror) != 0) angle = 0u - angle;
    angle = (angle + static_cast<uint32_t>(load<int16_t>(ai + kAiHeading))) & 0xFFFF;
    const float slope = -call_game<float>(kTanU16, static_cast<int32_t>(static_cast<int16_t>(angle)));
    if (slope == 0.0f) {
        const int32_t relative =
            static_cast<int16_t>(angle - static_cast<uint32_t>(load<int16_t>(team + kAimTeamHeading)));
        const float post =
            relative >= 0 ? load<float>(team + kAimTeamFirstPost) : load<float>(team + kAimTeamSecondPost);
        set_aim(post * kStraightReach);
    } else {
        const float run = load<float>(record + kAimRecordTarget) - load<float>(player + kAimPlayerX);
        set_aim(load<float>(player + kAimPlayerZ) - run / slope);
    }

    float depth;
    if (kDepthStart > std::fabs(load<float>(player + kAimPlayerX))) {
        depth = kNearDepth;
    } else {
        depth = (std::fabs(load<float>(player + kAimPlayerX)) + kDepthStartNeg) * kDepthRise / kDepthRange + kNearDepth;
    }
    set_aim(aim() * (kPostOffset / (depth + kPostOffset)));

    const int32_t turn = static_cast<int16_t>(load<int16_t>(ai + kAiFacing) - load<int16_t>(team + kAimTeamHeading));
    const uint32_t turnSize = static_cast<uint16_t>(turn < 0 ? -turn : turn);
    if (kPostOffset > std::fabs(aim())) {
        const uint32_t kind = !(turnSize >= kTurnNarrow) ? kKindInside : turn >= 0 ? kKindLeft : kKindRight;
        store<float>(frame[kLocalAim], aim());
        if (post_aim(kind)) set_aim(load<float>(frame[kLocalAim]));
    } else {
        float factor;
        const bool towardsCentre = (turn < 0 && load<float>(player + kAimPlayerZ) > 0.0f) ||
                                   (turn > 0 && 0.0f > load<float>(player + kAimPlayerZ));
        if (!towardsCentre)
            factor = kScaleAway;
        else if (kCloseZ > std::fabs(load<float>(player + kAimPlayerZ)))
            factor = kScaleClose;
        else if (kPostZ > std::fabs(load<float>(player + kAimPlayerZ)))
            factor = 1.0f;
        else
            factor = kScaleFar;
        if (turnSize > kTurnWide && post_aim(turn >= 0 ? kKindTurnLeft : kKindTurnRight)) {
            factor = load<float>(frame[kLocalAim]);
        }
        set_aim(aim() * factor);
    }
    take_drift(ai + kAiReference);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F5A9C, shot_choose_aim, game::player::shot_choose_aim)
VS2_GAME_FUNCTION(0x0C0F5CBA, shot_adjust_aim, game::player::shot_adjust_aim)
VS2_GAME_FUNCTION(0x0C0F602E, shot_post_aim, game::player::shot_post_aim)
