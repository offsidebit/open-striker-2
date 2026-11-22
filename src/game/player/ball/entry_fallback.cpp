// The fallback choice of a ball action entry's target (ball_entry_select_player_fallback), run by
// ball_start_action_generic when the entry's target byte (+39) is still -2 after the pass scan.
//
// A first step picks one of seven ways by the entry and the action profile (+136); each is a function of its own in
// the original (it pops its frame and jumps on with the same arguments):
//  * the heading toward the team's cell-0 member is allowed: the team's marked mate becomes the target, aimed at
//    directly, at a reference player, or where the line from the player to the goal mouth crosses the mate's x;
//  * entry kind 11: the nearest team-mate around a point turned off the heading by the profile's turn polynomial;
//  * entry kind 13: the nearest team-mate ahead (profiles 114 and 116) or a reach toward the goal post;
//  * profile 105: a reach set by the distance from the centre line, the heading nudged toward the goal;
//  * profiles 95 and 96 for calm styles: a reach from where the heading crosses the goal or the goal line;
//  * the near focus with a plain entry: the target the control record names along the heading, or the nearest
//    team-mate, or (outside mode 1) a reach toward the side's point;
//  * plain entries (kinds 0 and 5): a reach to the goal or the touch line, refined by the profile, the action class
//    and the wide-mate option.
// Most ways end by placing the record's point around the world reference with player_polar_point_around_world_ref.
// The reach and target semantics are read from the code; their role in the match is not established further.
#include <cmath>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTanU16 = 0x0C027970;              // math_tan_u16(angle) -> float
constexpr uint32_t kFindTableRow = 0x0C0A49DA;        // ai_find_table_row(player, 1, &limit, &kind)
constexpr uint32_t kTeamMarkSign = 0x0C0B0A4C;        // player_team_mark_sign(player) -> +1 / -1
constexpr uint32_t kPolarAroundWorldRef = 0x0C0B0CE4; // player_polar_point_around_world_ref(record, angle, radius)
constexpr uint32_t kClassifyAction = 0x0C0B1D92;      // ball_classify_action(side, heading) -> class
constexpr uint32_t kActionCodeFromAngle = 0x0C0B1DF8; // player_action_code_from_angle(side, heading) -> code
constexpr uint32_t kClassifyActionB = 0x0C0B1EDE;     // ball_classify_action_coarse(side, code) -> 0/1/2
constexpr uint32_t kEntryHeadingAllowed = 0x0C0B3C74; // ball_entry_heading_allowed(record, player) -> 0/1
constexpr uint32_t kWideMateOption = 0x0C0B4124;      // player_wide_mate_option(record, player) -> 0/1
constexpr uint32_t kProbeAdvance = 0x0C0DA91A;        // player_probe_advance(player, end frame)
constexpr uint32_t kFindNearestExcl1 = 0x0C0E1B1A;    // team_find_nearest_excl1(side, skip, 1, x, z) -> number
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;       // math_polar_offset16(angle, &x, &z, x0, z0, radius)
constexpr uint32_t kAngleNearClass = 0x0C1024AC;      // player_angle_near_class(team, angle, 4) -> class
constexpr uint32_t kAngleWithinLimit = 0x0C102502;    // player_angle_within_limit(team, angle, 4) -> class
constexpr uint32_t kSegmentHit = 0x0C109D76;          // math_segment_hit_bool(ax, az, bx, bz, cx, cz, dx, dz)
constexpr uint32_t kSegmentIntersection = 0x0C109D98; // math_segment_intersection(&x, &z, segments...) -> 0/1

// The frames of the eight parts: saved registers, pr and MACL, then the locals.
constexpr uint32_t kDispatchFrame = 6 * 4 + 8 + 4;
constexpr uint32_t kMarkFrame = 5 * 4 + 8 + 8;
constexpr uint32_t kArcFrame = 3 * 4 + 8 + 12;
constexpr uint32_t kHoldFrame = 5 * 4 + 4 + 8 + 16;
constexpr uint32_t kNarrowFrame = 3 * 4 + 8;
constexpr uint32_t kGoalFrame = 5 * 4 + 16 + 8 + 32;
constexpr uint32_t kFocusFrame = 6 * 4 + 4 + 8 + 28;
constexpr uint32_t kReachFrame = 6 * 4 + 16 + 8 + 24;

// The action profiles: 96-byte records, numbered from the table's start.
constexpr uint32_t kProfileTable = 0x0C135AE4, kProfileSize = 96;
constexpr uint32_t kProfileReachLimit = 76;   // float of a profile
constexpr uint32_t kProfileTurnA = 36, kProfileTurnB = 40, kProfileTurnC = 44;  // floats: the turn polynomial

// The ball action record and its 44-byte entries.
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryX = 0, kEntryZ = 4;  // floats: the entry's target point (the side's point by side index)
constexpr uint32_t kEntryReach = 8;           // float
constexpr uint32_t kEntryKind = 37;           // u8
constexpr uint32_t kEntryTarget = 39;         // s8: the target player's number, -2 for none
constexpr uint32_t kRecordEntryIndex = 132;   // u8
constexpr uint32_t kRecordProfile = 136;      // word: the action profile
constexpr uint32_t kRecordHeading = 148;      // word: 16-bit heading
constexpr uint32_t kRecordMode = 173;         // u8
constexpr uint32_t kRecordReachLow = 176, kRecordReachMid = 180, kRecordReachHigh = 184;  // floats
constexpr uint32_t kRecordSpan188 = 188, kRecordSpan192 = 192;  // floats, set to 10 with a marked mate
constexpr uint32_t kRecordRadius = 196;       // float
constexpr uint32_t kRecordAimX = 200, kRecordAimZ = 204;  // floats
constexpr uint32_t kRecordHeadingTrim = 216;  // s16: added to the heading for profile 80
constexpr uint32_t kRecordTrimMode = 248;     // s8: 3 applies the trim
constexpr uint32_t kRecordLateStart = 252;    // word
constexpr uint32_t kRecordTargetNumber = 292; // word
constexpr uint32_t kRecordPointX = 296, kRecordPointZ = 300;  // floats
constexpr uint32_t kRecordStage = 304;        // u8: 1 target along the heading, 2 nearest mate
constexpr uint32_t kRecordStill = 312;        // word

// The player, his AI record and the team record.
constexpr uint32_t kPlayerNumber = 12, kPlayerSide = 14;  // s8
constexpr uint32_t kPlayerAnimation = 68;     // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiActionCode = 52;        // word
constexpr uint32_t kAiRole = 65;              // s8
constexpr uint32_t kAiMarkValue = 148;        // float
constexpr uint32_t kAiStyle = 176;            // s8
constexpr uint32_t kAiFlags = 180;            // word
constexpr uint32_t kAiAction = 628;           // word: the current action record (word +136)
constexpr uint32_t kAiBaseHeading = 660;      // word
constexpr uint32_t kAiLinkedFlag = 836;       // u8: 1 when +838 names a linked animation
constexpr uint32_t kAiLinkedAnimation = 838;  // u16
constexpr uint32_t kTeamMembers = 4;          // words: player numbers by cell
constexpr uint32_t kTeamSideCodeRight = 60, kTeamSideCodeLeft = 61;  // s8: by the sign of x
constexpr uint32_t kTeamMarkRight = 58, kTeamMarkLeft = 59;          // s8: by the sign of z
constexpr uint32_t kTeamPosts = 64;           // floats indexed by a class: post positions in units
constexpr uint32_t kTeamSignA = 72, kTeamSignB = 76;  // floats: +-1, signs of goal-line x positions
constexpr uint32_t kTeamMarkedCell = 347;     // s8
constexpr uint32_t kTeamLineX = 752, kTeamLineZ = 756;  // floats: the far end of the focus segment
constexpr uint32_t kAnimationMotion = 17;     // s8 of an animation record

// The match context and its records.
constexpr uint32_t kCtxWorld = 4, kCtxFocus = 24, kCtxObjects = 56, kCtxTeams = 76, kCtxPlayers = 196;
constexpr uint32_t kCtxReferencePlayer = 296;  // word: a player record
constexpr uint32_t kWorldBall = 14488, kBallX = 8;
constexpr uint32_t kFocusKind = 10;            // u8
constexpr uint32_t kFocusTarget = 340;         // s8: a player number, -2 for none
constexpr uint8_t kFocusKindNear = 5;

constexpr float kMinSquared = 0x1.ad7f28p-24f;  // 1e-7 (0x33D6BF94): below it the distance is 0
constexpr float kGoalLineX = 52.5f;
constexpr float kPostUnit = 0x1.123d7p+2f;      // 4.285 (0x40891EB8)
constexpr float kPostUnitWide = 34.0f;
constexpr float kAreaLineX = 0x1.62b85p+5f;     // 44.34 (0x42315C28)
constexpr float kAreaHalfWidth = 0x1.233332p+3f;  // 9.1 (0x41119999)
constexpr float kHalfwayTouchX = 26.25f;
constexpr float kNoReach = 20000.0f;

constexpr int8_t kNoPlayer = -2;
constexpr uint32_t kSearchMode = 1, kClassQuery = 4;
constexpr uint8_t kClassNone = 4;
constexpr uint32_t kEighthTurn = 8191;

uint32_t profile(uint32_t number) { return kProfileTable + kProfileSize * number; }

uint32_t bits_of(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// The record's current entry (mulu.w, leaving the product in MACL).
uint32_t current_entry(uint32_t record) {
    return record + multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
}

int32_t side_of(uint32_t player) { return load<int8_t>(player + kPlayerSide); }

uint32_t team_of(ContextPointer context, uint32_t player) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(side_of(player)));
}

uint32_t player_by_number(ContextPointer context, uint32_t number) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * number);
}

uint32_t animation_record(ContextPointer context, uint32_t index) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxObjects) + 4 * index);
}

float post(uint32_t team, uint32_t index) { return load<float>(team + kTeamPosts + 4 * index); }

// sqrt(dx * dx + dz * dz), or 0 below kMinSquared.
float guarded_distance(float dx, float dz) {
    const float squared = dx * dx + dz * dz;
    return kMinSquared > squared ? 0.0f : std::sqrt(squared);
}

uint8_t action_class_b(uint32_t player, uint32_t ai) {
    return static_cast<uint8_t>(call_game<uint32_t>(kClassifyActionB, static_cast<uint32_t>(side_of(player)),
                                                    load<uint32_t>(ai + kAiActionCode)));
}

// The near-the-centre band of the original: |x| < 47.5.
bool within_wide_band(uint32_t player) {
    return 47.5f > load<float>(player + kPlayerX) && load<float>(player + kPlayerX) > -47.5f;
}

float clamp_to_reach(uint32_t record, float reach) {
    if (reach > load<float>(record + kRecordReachHigh)) return load<float>(record + kRecordReachHigh);
    if (load<float>(record + kRecordReachLow) > reach) return load<float>(record + kRecordReachLow);
    return reach;
}

void place_around_world_reference(uint32_t record, float radius) {
    call_game(kPolarAroundWorldRef, record, load<uint32_t>(record + kRecordHeading), radius);
}

// The distance to the side line the heading crosses at the goal post that player_angle_within_limit names: the
// post's z (34 per unit) less the player's z, over the cosine of an eighth turn.
float reach_to_post(uint32_t record, uint32_t player, uint32_t team) {
    const uint32_t postIndex = static_cast<uint8_t>(
        call_game<uint32_t>(kAngleWithinLimit, team, load<uint32_t>(record + kRecordHeading), kClassQuery));
    const float cosine = math::fsca_sin_cos(kEighthTurn).cos;
    return (post(team, postIndex) * kPostUnitWide - load<float>(player + kPlayerZ)) / cosine;
}

// Where the heading crosses the goal: with the lateral distance to the post (44.34 per unit) over the tangent of
// the heading, inside the goal area's width (+-9.1) the area line counts, else the goal line; the distance along x
// to it over the heading's (negated) sine. The lateral value stays on the stack across math_tan_u16, as in the
// original.
float reach_across_goal(uint32_t record, uint32_t player, uint32_t team, uint32_t postIndex, float negatedSine) {
    const float lateral = post(team, postIndex) * kAreaLineX - load<float>(player + kPlayerX);
    float tangent;
    {
        const PushedWords kept{bits_of(lateral)};
        tangent = call_game<float>(kTanU16, static_cast<uint32_t>(load<int16_t>(record + kRecordHeading)));
    }
    const float z = lateral / tangent + load<float>(player + kPlayerZ);
    const float lineX = (kAreaHalfWidth > z && z > -kAreaHalfWidth) ? post(team, postIndex) * kAreaLineX
                                                                    : post(team, postIndex) * kGoalLineX;
    return (-lineX + load<float>(player + kPlayerX)) / negatedSine;
}

// ---- the team's marked mate (the heading toward the cell-0 member is allowed)
void target_marked_mate(uint32_t record, uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kMarkFrame);
    constexpr uint32_t kLocalLimit = 0, kLocalKind = 4;  // ai_find_table_row's outputs
    constexpr uint8_t kKindMarkFirst = 2, kKindMarkNext = 9;
    constexpr uint32_t kProfileMarkFirst = 12, kProfileMarkNext = 19;
    constexpr uint8_t kMotionDirect = 1, kMotionDirectAlt = 26, kMotionReference = 23, kMotionLinked = 1;

    const uint32_t entry = current_entry(record);
    const uint32_t team = team_of(context, player);
    const uint32_t cell = static_cast<uint32_t>(load<int8_t>(team + kTeamMarkedCell));
    const uint32_t mate = player_by_number(context, load<uint32_t>(team + kTeamMembers + 4 * cell));
    const uint32_t mateAi = load<uint32_t>(mate + kPlayerAi);
    const int8_t mateMotion = load<int8_t>(
        animation_record(context, static_cast<uint32_t>(load<int16_t>(mate + kPlayerAnimation))) + kAnimationMotion);

    const bool first = load<int8_t>(entry + kEntryKind) == 0;
    store<uint32_t>(record + kRecordProfile, profile(first ? kProfileMarkFirst : kProfileMarkNext));
    store<uint8_t>(entry + kEntryKind, first ? kKindMarkFirst : kKindMarkNext);

    const uint8_t motion = static_cast<uint8_t>(mateMotion);
    if (motion == kMotionDirect || motion == kMotionDirectAlt) {
        const float x = load<float>(mate + kPlayerX);
        store<float>(entry + kEntryX, x);
        store<float>(record + kRecordAimX, x);
        const float z = load<float>(mate + kPlayerZ);
        store<float>(entry + kEntryZ, z);
        store<float>(record + kRecordAimZ, z);
    } else if (motion == kMotionReference ||
               (load<uint8_t>(mateAi + kAiLinkedFlag) == 1 &&
                load<uint8_t>(animation_record(context, load<uint16_t>(mateAi + kAiLinkedAnimation)) +
                              kAnimationMotion) == kMotionLinked)) {
        // The mate's animation is played ahead to its end frame; the reference player is the aim.
        const uint32_t reference = load<uint32_t>(context.address + kCtxReferencePlayer);
        call_game(kFindTableRow, mate, kSearchMode, frame[kLocalKind], frame[kLocalLimit]);
        call_game(kProbeAdvance, mate, static_cast<float>(load<int32_t>(frame[kLocalLimit])));
        const float x = load<float>(reference + kPlayerX);
        store<float>(entry + kEntryX, x);
        store<float>(record + kRecordAimX, x);
        const float z = load<float>(reference + kPlayerZ);
        store<float>(entry + kEntryZ, z);
        store<float>(record + kRecordAimZ, z);
    } else {
        // The goal mouth of the mate's team: its goal line and the post the mate's side of the pitch names; the
        // target is where the line from the player to it crosses the mate's x.
        const uint32_t mateTeam = team_of(context, mate);
        store<float>(record + kRecordAimX, load<float>(mateTeam + kTeamSignB) * kGoalLineX);
        const uint32_t mark =
            static_cast<uint32_t>(load<float>(mate + kPlayerZ) > 0.0f ? load<int8_t>(mateTeam + kTeamMarkRight)
                                                                      : load<int8_t>(mateTeam + kTeamMarkLeft));
        store<float>(record + kRecordAimZ, post(mateTeam, mark) * kPostUnit);
        store<float>(entry + kEntryX, load<float>(mate + kPlayerX));

        const float aimZ = load<float>(record + kRecordAimZ), playerZ = load<float>(player + kPlayerZ);
        const float aimX = load<float>(record + kRecordAimX), playerX = load<float>(player + kPlayerX);
        const float mateX = load<float>(mate + kPlayerX);
        const float numerator = (mateX * (aimZ - playerZ) + aimX * playerZ) - playerX * aimZ;
        store<float>(entry + kEntryZ, numerator / (aimX - playerX));
        store<float>(record + kRecordAimX, load<float>(entry + kEntryX));
        store<float>(record + kRecordAimZ, load<float>(entry + kEntryZ));
    }

    store<uint8_t>(entry + kEntryTarget, load<int8_t>(mate + kPlayerNumber));
    const float value = load<float>(mateAi + kAiMarkValue);
    store<float>(record + kRecordReachHigh, value);
    store<float>(record + kRecordRadius, value);
    store<float>(record + kRecordReachMid, load<float>(record + kRecordRadius) + 5.0f);
    store<float>(record + kRecordReachLow, load<float>(record + kRecordRadius) + -5.0f);
    store<float>(record + kRecordSpan192, 10.0f);
    store<float>(record + kRecordSpan188, 10.0f);
}

// ---- entry kind 11: the nearest team-mate around a point off the heading
void target_along_arc(uint32_t record, uint32_t player) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kArcFrame);
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    const uint32_t entry = current_entry(record);
    const int8_t sign = static_cast<int8_t>(call_game<uint32_t>(kTeamMarkSign, player));
    const float radius = load<float>(record + kRecordRadius);
    const uint32_t chosen = load<uint32_t>(record + kRecordProfile);
    // The profile's turn: (a * r) * r + b * r + c, toward the team's mark.
    const float square = load<float>(chosen + kProfileTurnA) * radius;
    const float linear = load<float>(chosen + kProfileTurnB) * radius;
    const float turn = static_cast<float>(sign) * ((radius * square + linear) + load<float>(chosen + kProfileTurnC));
    const uint32_t heading = (op_ftrc(turn) + load<uint32_t>(record + kRecordHeading)) & 0xFFFF;
    call_game(kPolarOffset16, heading, frame[kLocalX], frame[kLocalZ], load<float>(player + kPlayerX),
              load<float>(player + kPlayerZ), radius);
    const uint32_t nearest = call_game<uint32_t>(kFindNearestExcl1, static_cast<uint32_t>(side_of(player)),
                                                 signed_index(load<int8_t>(player + kPlayerNumber)), kSearchMode,
                                                 load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
    store<uint8_t>(entry + kEntryTarget, nearest);
}

// ---- entry kind 13: a team-mate ahead (profiles 114 and 116) or the reach toward the post
void target_hold(uint32_t record, uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kHoldFrame);
    constexpr uint32_t kLocalX = 4, kLocalZ = 8;
    constexpr uint32_t kProfileHoldA = 114, kProfileHoldB = 116;
    constexpr int8_t kStyleShort = 1, kStyleLong = 2;
    constexpr float kHalf = 0.5f;

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t entry = current_entry(record);
    const uint32_t team = team_of(context, player);
    const uint32_t chosen = load<uint32_t>(record + kRecordProfile);
    if (chosen == profile(kProfileHoldA) || chosen == profile(kProfileHoldB)) {
        call_game(kPolarOffset16, load<uint32_t>(record + kRecordHeading), frame[kLocalX], frame[kLocalZ],
                  load<float>(player + kPlayerX), load<float>(player + kPlayerZ), load<float>(record + kRecordRadius));
        const uint32_t nearest = call_game<uint32_t>(kFindNearestExcl1, static_cast<uint32_t>(side_of(player)),
                                                     signed_index(load<int8_t>(player + kPlayerNumber)), kSearchMode,
                                                     load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
        if (load<int8_t>(ai + kAiStyle) == kStyleShort)
            store<float>(record + kRecordReachHigh, 30.0f);
        else if (load<int8_t>(ai + kAiStyle) == kStyleLong)
            store<float>(record + kRecordReachHigh, 32.0f);
        store<float>(entry + kEntryReach, load<float>(record + kRecordReachHigh));
        if (nearest != static_cast<uint32_t>(kNoPlayer) && load<int8_t>(ai + kAiStyle) != kStyleShort) {
            // Half of the mate's distance beyond the reach is added.
            const uint32_t mate = player_by_number(context, nearest);
            const float distance = guarded_distance(load<float>(player + kPlayerX) - load<float>(mate + kPlayerX),
                                                    load<float>(player + kPlayerZ) - load<float>(mate + kPlayerZ));
            const float beyond = distance - load<float>(record + kRecordReachHigh);
            if (beyond > 0.0f) store<float>(entry + kEntryReach, kHalf * beyond + load<float>(entry + kEntryReach));
        }
        store<uint8_t>(entry + kEntryTarget, nearest);
    } else {
        const float reach = std::fabs(reach_to_post(record, player, team)) * kHalf;
        store<float>(entry + kEntryReach, clamp_to_reach(record, reach));
    }
    place_around_world_reference(record, load<float>(entry + kEntryReach));
}

// ---- profile 105: the reach by the distance from the centre line, the heading nudged toward the goal
void target_narrow(uint32_t record, uint32_t player) {
    constexpr uint8_t kCodeLeft = 1, kCodeRight = 7;
    constexpr float kReachBase = 0x1.323f7cp+5f;   // 38.281 (0x42191FBE)
    constexpr float kReachSlope = 0x1.e04188p-2f;  // 0.469 (0x3EF020C4)
    constexpr float kNudgeScale = 2048.0f;
    constexpr float kLongStyleScale = 0x1.199998p+0f;  // 1.1 (0x3F8CCCCC)
    uint32_t entry;
    {
        const SavedMacl savedMacl;
        const GuestFrame frame(kNarrowFrame);
        entry = current_entry(record);
        const uint32_t code = call_game<uint32_t>(kActionCodeFromAngle, static_cast<uint32_t>(side_of(player)),
                                                  load<uint32_t>(record + kRecordHeading));
        const uint8_t style = static_cast<uint8_t>(load<int8_t>(load<uint32_t>(player + kPlayerAi) + kAiStyle));
        const float z = std::fabs(load<float>(player + kPlayerZ));
        const float reach = kReachBase - (kPostUnitWide - z) * kReachSlope;
        store<float>(record + kRecordReachHigh, reach);
        store<float>(entry + kEntryReach, reach);
        if (style == 0 || style == 1) {
            const uint32_t nudge = op_ftrc(z / kPostUnitWide * kNudgeScale);
            const uint32_t heading = static_cast<uint32_t>(load<int16_t>(record + kRecordHeading));
            if (static_cast<uint8_t>(code) == kCodeLeft)
                store<uint32_t>(record + kRecordHeading, (heading + nudge) & 0xFFFF);
            else if (static_cast<uint8_t>(code) == kCodeRight)
                store<uint32_t>(record + kRecordHeading, (heading - nudge) & 0xFFFF);
        } else {
            store<float>(entry + kEntryReach, load<float>(entry + kEntryReach) * kLongStyleScale);
        }
    }
    // The original jumps to the placement after popping its frame.
    tail_call_game(kPolarAroundWorldRef, record, load<uint32_t>(record + kRecordHeading),
                   load<float>(entry + kEntryReach));
}

// ---- profiles 95 and 96 with a calm style: the reach to where the heading crosses the goal or the goal line
void target_goal(uint32_t record, uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kGoalFrame);
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    constexpr uint32_t kQuarterTurn = 16383, kThreeQuarterTurn = 49151;
    constexpr uint32_t kProfileWide = 95;
    constexpr float kSideZ = 34.0f, kProbeRadius = 200.0f;
    constexpr float kWideReachLow = 16.0f, kWideScale = 0.5f;
    constexpr float kScale = 0x1.999998p-2f;  // 0.4 (0x3ECCCCCC)

    const uint32_t entry = current_entry(record);
    const uint32_t team = team_of(context, player);
    // The touch line the heading points to: z = -34 for headings in the half turn around a quarter turn, else 34.
    const int32_t heading = static_cast<int32_t>(load<uint32_t>(record + kRecordHeading));
    const float sideZ =
        (heading >= static_cast<int32_t>(kQuarterTurn) && !(heading > static_cast<int32_t>(kThreeQuarterTurn)))
            ? -kSideZ
            : kSideZ;
    call_game(kPolarOffset16, load<uint32_t>(record + kRecordHeading), frame[kLocalX], frame[kLocalZ],
              load<float>(player + kPlayerX), load<float>(player + kPlayerZ), kProbeRadius);
    const float goalX = load<float>(team + kTeamSignA) * kGoalLineX;
    const auto heading_crosses = [&](float ax, float az, float bx, float bz) {
        return call_game<int32_t>(kSegmentHit, ax, az, bx, bz, load<float>(player + kPlayerX),
                                  load<float>(player + kPlayerZ), load<float>(frame[kLocalX]),
                                  load<float>(frame[kLocalZ])) != 0;
    };

    float reach;
    if (heading_crosses(-kGoalLineX, sideZ, kGoalLineX, sideZ)) {
        reach = std::fabs(reach_to_post(record, player, team));
    } else {
        // Else across the goal line, at most the record's high reach.
        bool crossesGoal = false;
        float across = 0.0f;
        if (heading_crosses(goalX, kSideZ, goalX, -kSideZ)) {
            const uint8_t postIndex = static_cast<uint8_t>(
                call_game<uint32_t>(kAngleNearClass, team, load<uint32_t>(record + kRecordHeading), kClassQuery));
            const float negatedSine = -math::fsca_sin_cos(load<uint16_t>(record + kRecordHeading)).sin;
            if (!(negatedSine == 0.0f)) {
                across = reach_across_goal(record, player, team, postIndex, negatedSine);
                crossesGoal = true;
            }
        }
        const float high = load<float>(record + kRecordReachHigh);
        reach = crossesGoal && !(across > high) ? across : high;
    }

    float scale = kScale;
    if (load<uint32_t>(record + kRecordProfile) == profile(kProfileWide)) {
        store<float>(record + kRecordReachLow, kWideReachLow);
        scale = kWideScale;
    }
    reach = clamp_to_reach(record, reach * scale);
    store<float>(entry + kEntryReach, reach);
    place_around_world_reference(record, reach);
}

// ---- the near focus with a plain entry
uint16_t heading_spread(uint32_t difference) {
    const int16_t signedDifference = static_cast<int16_t>(difference);
    return static_cast<uint16_t>(signedDifference >= 0 ? signedDifference : -signedDifference);
}

// Outside mode 1: the target is the record's number and the point the side's entry holds; the heading turns to
// it and the reach is its distance (halved when the heading was near the AI's, or 2 with profile 115 when it was
// far off, for stage 1).
void reach_to_side_point(uint32_t record, uint32_t player, ContextPointer context, uint32_t entry, uint32_t spread) {
    constexpr uint32_t kSpreadNear = 12287, kSpreadFar = 20479;
    constexpr uint8_t kStageHeading = 1;
    constexpr uint32_t kProfileFarOff = 115;
    constexpr float kFarOffReach = 2.0f;

    store<uint8_t>(entry + kEntryTarget, load<int8_t>(record + kRecordTargetNumber));
    const auto side_point = [&] { return record + static_cast<uint32_t>(multiply_s16(kEntrySize, side_of(player))); };
    store<float>(entry + kEntryX, load<float>(side_point() + kEntryX));
    store<float>(entry + kEntryZ, load<float>(side_point() + kEntryZ));
    const int32_t toward = context_angle(context, load<float>(entry + kEntryX) - load<float>(player + kPlayerX),
                                         load<float>(entry + kEntryZ) - load<float>(player + kPlayerZ));
    store<uint32_t>(record + kRecordHeading, static_cast<uint16_t>(static_cast<int16_t>(toward)));
    const auto distance = [&] {
        return guarded_distance(load<float>(player + kPlayerX) - load<float>(entry + kEntryX),
                                load<float>(player + kPlayerZ) - load<float>(entry + kEntryZ));
    };
    if (load<uint8_t>(record + kRecordStage) != kStageHeading) {
        store<float>(entry + kEntryReach, distance());
    } else if (spread < kSpreadNear) {
        store<float>(entry + kEntryReach, distance() * 0.5f);
    } else if (spread < kSpreadFar) {
        store<float>(entry + kEntryReach, distance());
    } else {
        store<float>(entry + kEntryReach, kFarOffReach);
        store<uint32_t>(record + kRecordProfile, profile(kProfileFarOff));
    }
}

void target_focus(uint32_t record, uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kFocusFrame);
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalCrossZ = 16, kLocalCrossX = 20;
    constexpr uint32_t kSpreadNear = 12287, kSpreadFar = 20479;
    constexpr uint8_t kModeHeading = 1, kStageHeading = 1, kStageNearest = 2;
    constexpr float kMarkRadius = 10.0f;

    const uint32_t entry = current_entry(record);
    const uint32_t team = team_of(context, player);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t heading = load<uint32_t>(record + kRecordHeading);
    const uint32_t spread = heading_spread(heading - load<uint32_t>(ai + kAiBaseHeading));
    if (load<uint8_t>(record + kRecordMode) != kModeHeading) {
        reach_to_side_point(record, player, context, entry, spread);
        return;
    }

    // Along the heading when it is near the AI's (unless a late start) or not too far off.
    const bool alongHeading =
        spread < kSpreadNear ? load<uint32_t>(record + kRecordLateStart) == 0 : spread < kSpreadFar;
    bool missed = false;
    if (alongHeading) {
        call_game(kPolarOffset16, heading, frame[kLocalX], frame[kLocalZ], load<float>(player + kPlayerX),
                  load<float>(player + kPlayerZ), load<float>(record + kRecordReachMid));
        const float lineX = load<float>(team + kTeamLineX), lineZ = load<float>(team + kTeamLineZ);
        store<float>(frame[kLocalCrossZ], 0.0f);
        store<float>(frame[kLocalCrossX], 0.0f);
        const int8_t named = load<int8_t>(load<uint32_t>(context.address + kCtxFocus) + kFocusTarget);
        if (named != kNoPlayer) {
            // Where the heading's segment crosses the one from the named player to the team's line point.
            const uint32_t target = player_by_number(context, signed_index(named));
            const bool crosses =
                call_game<int32_t>(kSegmentIntersection, frame[kLocalCrossX], frame[kLocalCrossZ],
                                   load<float>(player + kPlayerX), load<float>(player + kPlayerZ),
                                   load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]),
                                   load<float>(target + kPlayerX), load<float>(target + kPlayerZ), lineX, lineZ) != 0;
            if (!crosses) {
                missed = true;
            } else {
                store<uint8_t>(record + kRecordStage, kStageHeading);
                store<uint8_t>(entry + kEntryTarget, named);
                store<uint32_t>(record + kRecordTargetNumber, signed_index(named));
                const float crossX = load<float>(frame[kLocalCrossX]), crossZ = load<float>(frame[kLocalCrossZ]);
                store<float>(entry + kEntryReach, guarded_distance(load<float>(player + kPlayerX) - crossX,
                                                                   load<float>(player + kPlayerZ) - crossZ));
                store<float>(record + kRecordPointX, load<float>(frame[kLocalCrossX]));
                store<float>(record + kRecordPointZ, load<float>(frame[kLocalCrossZ]));
            }
        }
    }

    if (!alongHeading || missed) {
        // The nearest team-mate around the far point; the record's point is 10 short of him toward it.
        store<uint8_t>(record + kRecordStage, kStageNearest);
        call_game(kPolarOffset16, heading, frame[kLocalX], frame[kLocalZ], load<float>(player + kPlayerX),
                  load<float>(player + kPlayerZ), load<float>(record + kRecordReachHigh));
        store<uint32_t>(record + kRecordTargetNumber,
                        call_game<uint32_t>(kFindNearestExcl1, static_cast<uint32_t>(side_of(player)),
                                            signed_index(load<int8_t>(player + kPlayerNumber)), kSearchMode,
                                            load<float>(frame[kLocalX]), load<float>(frame[kLocalZ])));
        store<uint8_t>(entry + kEntryTarget, load<int8_t>(record + kRecordTargetNumber));
        store<float>(entry + kEntryReach, load<float>(record + kRecordReachHigh));
        if (load<int8_t>(entry + kEntryTarget) != kNoPlayer) {
            const uint32_t mate = player_by_number(context, signed_index(load<int8_t>(entry + kEntryTarget)));
            int32_t toward;
            {
                // The original pushes the two output addresses across the direction call.
                const PushedWords kept{record + kRecordPointZ, record + kRecordPointX};
                toward = context_angle(context, load<float>(frame[kLocalX]) - load<float>(mate + kPlayerX),
                                       load<float>(frame[kLocalZ]) - load<float>(mate + kPlayerZ));
            }
            call_game(kPolarOffset16, static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(toward))),
                      record + kRecordPointX, record + kRecordPointZ, load<float>(mate + kPlayerX),
                      load<float>(mate + kPlayerZ), kMarkRadius);
        } else {
            store<float>(record + kRecordPointX, load<float>(frame[kLocalX]));
            store<float>(record + kRecordPointZ, load<float>(frame[kLocalZ]));
        }
    }
    call_game(kPolarAroundWorldRef, record, heading, load<float>(entry + kEntryReach));
}

// ---- plain entries (kinds 0 and 5)
constexpr uint32_t kAiFlagWide = 2;                 // bit of the AI flags
constexpr uint32_t kProfileClassPlain = 0, kProfileClassPlainLate = 1, kProfileWeak = 6, kProfileWeakLate = 7;
constexpr uint32_t kProfileInitial = 13, kProfileInitialLate = 14, kProfileNearBall = 17;
constexpr uint32_t kProfileHold = 29, kProfileHoldNext = 30;
constexpr uint32_t kProfileReachOut = 79, kProfileReachIn = 80, kProfileReachMid = 81;

int8_t side_code(uint32_t team, bool positive) {
    return load<int8_t>(team + (positive ? kTeamSideCodeRight : kTeamSideCodeLeft));
}

// Without a reach in range and without the wide-mate option: a wide AI player with code 0 on the side code 3
// keeps everything; else, with one of the first profiles, a calm class inside the band takes profile 80 and a
// longer reach. Returns false when the heading trim is to be skipped.
bool widen_reach(uint32_t record, uint32_t player, uint32_t team, uint32_t ai, uint32_t entry) {
    constexpr int8_t kRoleWide = 1, kSideCodeOut = 3;
    const uint32_t saved = load<uint32_t>(record + kRecordProfile);
    if ((load<uint32_t>(ai + kAiFlags) & kAiFlagWide) != 0 &&
        static_cast<uint8_t>(call_game<uint32_t>(kActionCodeFromAngle, static_cast<uint32_t>(side_of(player)),
                                                 load<uint32_t>(record + kRecordHeading))) == 0 &&
        load<int8_t>(ai + kAiRole) == kRoleWide) {
        const bool beyond = load<float>(player + kPlayerX) > load<float>(team + kTeamSignA) * kHalfwayTouchX;
        if (side_code(team, beyond) == kSideCodeOut) return false;
    }
    if (saved == profile(kProfileClassPlain) || saved == profile(kProfileClassPlainLate) ||
        saved == profile(kProfileWeak) || saved == profile(kProfileWeakLate)) {
        if (action_class_b(player, ai) <= 1 && within_wide_band(player)) {
            const uint32_t current = load<uint32_t>(record + kRecordProfile);
            const float extra =
                (current == profile(kProfileWeak) || current == profile(kProfileWeakLate)) ? 13.0f : 15.0f;
            store<float>(entry + kEntryReach, load<float>(entry + kEntryReach) + extra);
            store<uint32_t>(record + kRecordProfile, profile(kProfileReachIn));
        }
    }
    return true;
}

// The reach: the nearer of the side-line crossing and the goal crossing (each at most 20000), then by the entry
// and the profile. Returns false when the heading trim is to be skipped.
bool reach_toward_goal(uint32_t record, uint32_t player, uint32_t team, uint32_t ai, uint32_t entry) {
    constexpr float kPlainBonus = 14.0f, kPlainLimit = 12.0f, kInitialBonus = 27.0f, kInitialLimit = 30.0f;
    constexpr float kOtherBonus = 0.0f, kOtherLimit = 2000.0f, kMidReach = 35.0f;
    constexpr int8_t kStyleCalm = 0, kStyleFar = 3;

    const uint32_t nearClass = static_cast<uint8_t>(
        call_game<uint32_t>(kAngleNearClass, team, load<uint32_t>(record + kRecordHeading), kClassQuery));
    const uint32_t limitClass = static_cast<uint8_t>(
        call_game<uint32_t>(kAngleWithinLimit, team, load<uint32_t>(record + kRecordHeading), kClassQuery));
    float alongSide = kNoReach;
    if (limitClass != kClassNone) {
        const float cosine = math::fsca_sin_cos(load<uint16_t>(record + kRecordHeading)).cos;
        if (!(cosine == 0.0f)) {
            alongSide = (post(team, limitClass) * kPostUnitWide - load<float>(player + kPlayerZ)) / cosine;
            if (alongSide > kNoReach) alongSide = kNoReach;
        }
    }
    float acrossGoal = kNoReach;
    if (nearClass != kClassNone) {
        const float negatedSine = -math::fsca_sin_cos(load<uint16_t>(record + kRecordHeading)).sin;
        if (!(negatedSine == 0.0f)) {
            acrossGoal = reach_across_goal(record, player, team, nearClass, negatedSine);
            if (acrossGoal > kNoReach) acrossGoal = kNoReach;
        }
    }
    float reach = alongSide > acrossGoal ? acrossGoal : alongSide;

    const uint32_t chosen = load<uint32_t>(record + kRecordProfile);
    float bonus = kOtherBonus, limit = kOtherLimit;
    if (load<int8_t>(entry + kEntryKind) == 0) {
        bonus = kPlainBonus;
        limit = kPlainLimit;
    } else if (chosen == profile(kProfileInitial) || chosen == profile(kProfileInitialLate)) {
        bonus = kInitialBonus;
        limit = kInitialLimit;
    }
    const bool inRange = load<float>(record + kRecordReachHigh) + bonus > reach && reach > limit;
    if (!inRange && call_game<int32_t>(kWideMateOption, record, player) == 0)
        return widen_reach(record, player, team, ai, entry);

    if (load<int8_t>(entry + kEntryKind) == 0) {
        const bool calm = action_class_b(player, ai) <= 1 && within_wide_band(player);
        store<uint32_t>(record + kRecordProfile, profile(calm ? kProfileReachIn : kProfileReachOut));
        const float ceiling = load<float>(record + kRecordReachHigh) + bonus;
        if (reach > ceiling) reach = ceiling;
    } else {
        const uint32_t current = load<uint32_t>(record + kRecordProfile);
        const auto profile_limit = [&] {
            return load<float>(load<uint32_t>(record + kRecordProfile) + kProfileReachLimit);
        };
        if (current == profile(kProfileHold)) {
            store<uint32_t>(record + kRecordProfile, profile(kProfileHoldNext));
            reach = profile_limit();
        } else if (current == profile(kProfileInitial) || current == profile(kProfileInitialLate)) {
            const bool strongClass = action_class_b(player, ai) > 1;
            if (!strongClass && load<int8_t>(ai + kAiStyle) == kStyleCalm) {
                if (load<uint32_t>(load<uint32_t>(ai + kAiAction) + kRecordProfile) == 0)
                    store<uint32_t>(record + kRecordStill, 1);
                store<uint32_t>(record + kRecordProfile, profile(kProfileNearBall));
                if (load<uint32_t>(record + kRecordLateStart) != 0)
                    store<uint32_t>(record + kRecordProfile, load<uint32_t>(record + kRecordProfile) + kProfileSize);
                reach = profile_limit();
            } else if (strongClass || load<int8_t>(ai + kAiStyle) != kStyleFar) {
                store<uint32_t>(record + kRecordProfile, profile(kProfileReachMid));
                if (kMidReach > reach) reach = kMidReach;
            }
        } else if (reach > load<float>(record + kRecordReachHigh)) {
            reach = load<float>(record + kRecordReachHigh);
        }
    }
    store<float>(entry + kEntryReach, reach);
    place_around_world_reference(record, reach);
    return true;
}

void target_reach(uint32_t record, uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kReachFrame);
    constexpr uint8_t kStyleOpen = 2;
    constexpr int8_t kSideCodeOpen = 2, kTrimMode = 3;
    constexpr uint32_t kProfileTrimmed = kProfileReachIn;

    const uint32_t entry = current_entry(record);
    const uint32_t team = team_of(context, player);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint8_t style = static_cast<uint8_t>(load<int8_t>(ai + kAiStyle));
    bool open;
    if (style == 1 || style == 0) {
        open = true;
    } else if (style != kStyleOpen || (load<uint32_t>(ai + kAiFlags) & kAiFlagWide) != 0) {
        open = false;
    } else if (static_cast<uint8_t>(call_game<uint32_t>(kClassifyActionB, static_cast<uint32_t>(side_of(player)),
                                                        load<uint32_t>(record + kRecordHeading))) >= 2) {
        open = false;
    } else {
        const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
        const float ballX = load<float>(ball + kBallX);
        open = side_code(team, ballX > load<float>(team + kTeamSignB) * kHalfwayTouchX) == kSideCodeOpen;
    }
    if (open && !reach_toward_goal(record, player, team, ai, entry)) return;

    // With trim mode 3 and profile 80 the record's heading gets its trim added.
    if (load<int8_t>(record + kRecordTrimMode) == kTrimMode &&
        load<uint32_t>(record + kRecordProfile) == profile(kProfileTrimmed)) {
        const int32_t trimmed = load<int16_t>(record + kRecordHeadingTrim) + load<int16_t>(record + kRecordHeading);
        store<uint32_t>(record + kRecordHeading, static_cast<uint32_t>(trimmed) & 0xFFFF);
    }
}

// ---- the choice of the way
enum class Fallback { MarkedMate, AlongArc, Hold, Narrow, Goal, Focus, Reach, None };

Fallback choose_fallback(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint8_t kKindArc = 11, kKindHold = 13, kKindDefault = 5;
    constexpr uint32_t kProfileNarrow = 105, kProfileGoal = 95, kProfileGoalLate = 96;
    constexpr uint8_t kClassGoal = 1;

    const SavedMacl savedMacl;
    const GuestFrame frame(kDispatchFrame);
    const uint32_t entry = current_entry(record);
    const uint8_t kindOnEntry = load<uint8_t>(entry + kEntryKind);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint8_t style = static_cast<uint8_t>(load<int8_t>(ai + kAiStyle));
    const uint32_t chosen = load<uint32_t>(record + kRecordProfile);
    if (call_game<int32_t>(kEntryHeadingAllowed, record, player) != 0) return Fallback::MarkedMate;
    const uint8_t kind = load<uint8_t>(entry + kEntryKind);
    if (kind == kKindArc) return Fallback::AlongArc;
    if (kind == kKindHold) return Fallback::Hold;
    if (chosen == profile(kProfileNarrow)) return Fallback::Narrow;
    if ((chosen == profile(kProfileGoal) || chosen == profile(kProfileGoalLate)) && (style == 1 || style == 0) &&
        static_cast<uint8_t>(call_game<uint32_t>(kClassifyAction, static_cast<uint32_t>(side_of(player)),
                                                 load<uint32_t>(record + kRecordHeading))) == kClassGoal)
        return Fallback::Goal;
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxFocus) + kFocusKind) == kFocusKindNear &&
        load<int8_t>(entry + kEntryKind) == 0)
        return Fallback::Focus;
    if (kindOnEntry == 0 || kindOnEntry == kKindDefault) return Fallback::Reach;
    return Fallback::None;
}

}  // namespace

void entry_select_player_fallback(uint32_t record, uint32_t player, ContextPointer context) {
    // Each way runs after the choice's frame is gone, as the original jumps to it.
    switch (choose_fallback(record, player, context)) {
        case Fallback::MarkedMate: target_marked_mate(record, player, context); break;
        case Fallback::AlongArc: target_along_arc(record, player); break;
        case Fallback::Hold: target_hold(record, player, context); break;
        case Fallback::Narrow: target_narrow(record, player); break;
        case Fallback::Goal: target_goal(record, player, context); break;
        case Fallback::Focus: target_focus(record, player, context); break;
        case Fallback::Reach: target_reach(record, player, context); break;
        case Fallback::None: break;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B22E2, ball_entry_select_player_fallback, game::player::entry_select_player_fallback)
