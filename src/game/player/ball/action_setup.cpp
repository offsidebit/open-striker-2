// The main set-up of a ball action record (ball_action_setup_main, run by ball_start_action_generic right after the
// record reset). It stores the record's heading (+224: the AI record's base heading +660 plus the animation's
// offset +136, mirrored for players with flag bit 1) and then, by the player's animation (+68), picks the action
// profile - one of the 96-byte records of the table at 0C135AE4, whose result the caller keeps at +136 - and the kind
// byte (+37) of the record's current entry. Most animations name a fixed profile; a late start (+252) usually takes
// the following profile. Some refine the choice:
//  * by how far the record's heading is from the AI facing, and the player's distance from the goal line;
//  * by the first-target check and the pass state code (whose byte table at 0C138844 names a profile directly);
//  * by the action class of ball_classify_action_coarse and the AI style byte (+176);
//  * by the height values of the world's second reference record (+20 below 15, +24 below 10);
//  * by the goal-line target point, which is then stored as the side's target point.
// What the profiles hold is not established here; the names describe the selection.
#include <cmath>
#include <initializer_list>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlaceFirstTarget = 0x0C0AE4E2;     // ai_place_first_target(record, player)
constexpr uint32_t kHeadingWithinWindow = 0x0C0AE794;  // ai_heading_within_window(player) -> 0/1
constexpr uint32_t kPassStateCode = 0x0C0B072E;        // ai_pass_state_code(record, player) -> code
constexpr uint32_t kBallOffsetAbs = 0x0C0B1068;        // ai_ball_offset_abs(player) -> float
constexpr uint32_t kSlotCodeIsTwo = 0x0C0B10BE;        // ai_slot_code_is_two(side, x, z) -> 0/1
constexpr uint32_t kClassifyActionB = 0x0C0B1EDE;      // ball_classify_action_coarse(side, code) -> 0/1/2
constexpr uint32_t kGoalLineTarget = 0x0C0B3E90;       // ball_goal_line_target(record, player, &x, &z) -> 0/1
constexpr uint32_t kAngleInsideArc = 0x0C102404;       // player_angle_inside_arc(team, angle, value, arc) -> 0/1

// Saved r8, pr and MACL (12), then 68 bytes of locals.
constexpr uint32_t kFrameBytes = 12 + 68;
constexpr uint32_t kLocalTargetZ = 16, kLocalTargetX = 20;  // ball_goal_line_target's outputs

// The action profiles: 96-byte records, numbered from the table's start.
constexpr uint32_t kProfileTable = 0x0C135AE4, kProfileSize = 96;
constexpr uint32_t kPassStateProfiles = 0x0C138844;  // u8 per pass state code: a profile number

// The ball action record and its 44-byte entries.
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryTargetX = 12, kEntryTargetZ = 16;  // floats: the side's target point (entry = side)
constexpr uint32_t kEntryKind = 37;           // u8
constexpr uint32_t kRecordEntryIndex = 132;   // u8: the current entry
constexpr uint32_t kRecordHeading = 224;      // word: 16-bit heading
constexpr uint32_t kRecordFlag228 = 228, kRecordFlag232 = 232;  // words set to 1 by some animations
constexpr uint32_t kRecordLateStart = 252;    // word: non-zero takes the late variant (the next profile)
constexpr uint32_t kRecordFirstTarget = 276;  // word: non-zero allows the first-target check
constexpr uint32_t kRecordActor = 280;        // u8: the player's number
constexpr uint32_t kRecordPassFlag = 281;     // u8: set to 1 with a pass state code
constexpr uint32_t kRecordPassState = 282;    // u8: ai_pass_state_code's result
constexpr uint32_t kRecordStill = 312;        // word: set to 1 when the animation has no heading offset

// The player record.
constexpr uint32_t kPlayerNumber = 12;        // s8
constexpr uint32_t kPlayerSide = 14;          // s8
constexpr uint32_t kPlayerFlags = 24;         // word: bit 1 mirrors the animation's heading offsets
constexpr uint32_t kPlayerAnimation = 68;     // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;

// The player's AI record.
constexpr uint32_t kAiAlert = 17;             // s8: zero picks the profile by the heading spread
constexpr uint32_t kAiActionCode = 52;        // word: handed to ball_classify_action_coarse
constexpr uint32_t kAiRole = 65;              // s8
constexpr uint32_t kAiStyle = 176;            // s8
constexpr uint32_t kAiFlags = 180;            // word
constexpr uint32_t kAiFacing = 244;           // s16
constexpr uint32_t kAiBaseHeading = 660;      // word
constexpr uint32_t kAiAimHeading = 680;       // s16

// The animation record (context +56, indexed by the animation) and the team record.
constexpr uint32_t kAnimationTurn = 84, kAnimationOffset = 136;  // words: heading offsets
constexpr uint32_t kTeamCodeRight = 60, kTeamCodeLeft = 61;      // s8: by the sign of the player's x

// The match context and the world.
constexpr uint32_t kCtxWorld = 4, kCtxFocus = 24, kCtxObjects = 56, kCtxTeams = 76;
constexpr uint32_t kWorldBall = 14488;        // word: the ball record (x +8, z +16)
constexpr uint32_t kWorldReferenceB = 14492;  // word: a second reference record (floats +20, +24)
constexpr uint32_t kWorldEventFlag = 14680;   // s8
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kReferenceHeight = 20, kReferenceRise = 24;
constexpr uint32_t kFocusKind = 10;           // u8 of the focus record
constexpr uint8_t kFocusKindNear = 5;

constexpr uint32_t kAiFlagsBusy = 0xC;
constexpr uint32_t kHeadingSpreadWide = 12287, kAimSpreadNarrow = 8191;
constexpr uint32_t kTurnSpreadMin = 4095, kTurnSpreadMax = 16383;

constexpr float kGoalLineBand = 0x1.488f5cp+5f;  // 41.07 (0x422447AE)
constexpr float kFarOffset = 30.0f, kNearOffset = 8.0f, kShortOffset = 18.0f;
constexpr float kBallWideZ = 0x1.3e6664p+4f;     // 19.9 (0x419F3332)
constexpr float kPlayerWideZ = 0x1.419998p+4f;   // 20.1 (0x41A0CCCC)
constexpr float kWideArc = 22.5f;
constexpr float kLowHeight = 15.0f, kLowRise = 10.0f;

// Profile numbers (the profile is kProfileTable + 96 * number; the late variant of a profile is the next one).
constexpr uint32_t kProfileClassPlain = 0, kProfileClassStrong = 2, kProfileWeakClass = 6;
constexpr uint32_t kProfileStanding = 10, kProfileStep = 11, kProfileInitial = 13, kProfileFarBall = 15;
constexpr uint32_t kProfileNearBall = 17, kProfileGroup95 = 20, kProfileGroup111 = 22, kProfileGroup144 = 24;
constexpr uint32_t kProfileGroup418 = 29, kProfileFixedFirst = 31, kProfileFixedSecond = 36;
constexpr uint32_t kProfileHeightFirst = 41, kProfileHeightSecond = 53;  // every second profile from these
constexpr uint32_t kProfileFirstTarget = 61, kProfileFirstTargetLate = 62, kProfileGoalLine = 63;
constexpr uint32_t kProfileGroup429 = 65, kProfileGroup442 = 69, kProfileGroup688 = 70;
constexpr uint32_t kProfileGroup862 = 71, kProfileGroup863 = 72, kProfileWideBall = 73, kProfileGroup455 = 76;
constexpr uint32_t kProfileWideSide = 82, kProfileWideArc = 85;
constexpr uint32_t kProfileGroup214 = 86, kProfileGroup218 = 87, kProfileGroup87 = 88;
constexpr uint32_t kProfileHold97 = 97, kProfileClassStrongB = 98, kProfileClassPlainB = 100, kProfileRole = 106;
constexpr uint32_t kProfileHold110 = 110, kProfileStepFirst = 111, kProfileStepLast = 113;
constexpr uint32_t kProfileHold114 = 114, kProfileHold116 = 116;
constexpr uint32_t kProfileSpreadFar = 117, kProfileSpreadNear = 118, kProfileSpreadWide = 119;

// The entry kinds.
constexpr uint8_t kKindPlain = 0, kKindWindow = 1, kKindFixed = 4, kKindDefault = 5, kKindTargeted = 6;
constexpr uint8_t kKindLoose = 7, kKindHeight = 8, kKindWideSide = 10, kKindStep = 11, kKindWideArc = 12;
constexpr uint8_t kKindHold = 13;

constexpr int8_t kStyleFar = 3, kRoleA = 8, kRoleB = 2, kTeamCodeAim = 2;
constexpr int8_t kStyleStrong = 2;
constexpr uint32_t kFlagMirrored = 1;  // bit of the player's flags word

uint32_t profile(uint32_t number) { return kProfileTable + kProfileSize * number; }

bool is_profile(uint32_t chosen, std::initializer_list<uint32_t> numbers) {
    for (const uint32_t number : numbers)
        if (chosen == profile(number)) return true;
    return false;
}

// What the selections need, read on entry (the original keeps it in its frame).
struct Setup {
    ContextPointer context;
    uint32_t record, player, ai, team, animation, entry;
    bool lateStart;
    uint8_t style;  // the AI style byte (+176) as read on entry

    uint32_t late(uint32_t chosen) const { return lateStart ? chosen + kProfileSize : chosen; }
    void set_kind(uint8_t kind) const { store<uint8_t>(entry + kEntryKind, kind); }
    void set_actor() const { store<uint8_t>(record + kRecordActor, load<int8_t>(player + kPlayerNumber)); }
    int32_t side() const { return load<int8_t>(player + kPlayerSide); }
    // The record entry the side indexes, which holds the side's target point (muls.w leaves MACL set).
    uint32_t side_entry() const { return record + static_cast<uint32_t>(multiply_s16(side(), kEntrySize)); }
    bool mirrored() const { return ((load<uint32_t>(player + kPlayerFlags) >> 1) & kFlagMirrored) != 0; }
    uint32_t world() const { return load<uint32_t>(context.address + kCtxWorld); }
};

int16_t heading_difference(uint32_t a, uint32_t b) { return static_cast<int16_t>(a - b); }
uint16_t spread(int32_t difference) { return static_cast<uint16_t>(difference >= 0 ? difference : -difference); }

// The heading from the player to his side's target point (16 bits).
uint32_t heading_to_target_point(const Setup& s) {
    const float dz = load<float>(s.side_entry() + kEntryTargetZ) - load<float>(s.player + kPlayerZ);
    const float dx = load<float>(s.side_entry() + kEntryTargetX) - load<float>(s.player + kPlayerX);
    return static_cast<uint16_t>(static_cast<int16_t>(context_angle(s.context, dx, dz)));
}

// By how far the record's heading is from the AI facing: beyond 12287 one profile, else by whether the player is
// within 41.07 of the centre along x.
uint32_t profile_by_heading_spread(const Setup& s) {
    const int16_t difference =
        heading_difference(load<int16_t>(s.record + kRecordHeading), load<int16_t>(s.ai + kAiFacing));
    if (spread(difference) > kHeadingSpreadWide) return profile(kProfileSpreadWide);
    if (kGoalLineBand > std::fabs(load<float>(s.player + kPlayerX))) return profile(kProfileSpreadNear);
    return profile(kProfileSpreadFar);
}

uint8_t classify_action(const Setup& s) {
    return static_cast<uint8_t>(
        call_game<uint32_t>(kClassifyActionB, static_cast<uint32_t>(s.side()), load<uint32_t>(s.ai + kAiActionCode)));
}

// Class 2 with a style of 2 or more, or class 1 with style 3 (the style as read on entry, unsigned).
bool strong_class(const Setup& s) {
    const uint8_t actionClass = classify_action(s);
    return (actionClass == 2 && s.style >= kStyleStrong) || (actionClass == 1 && s.style == kStyleFar);
}

bool ai_busy(const Setup& s) { return (load<uint32_t>(s.ai + kAiFlags) & kAiFlagsBusy) != 0; }

// The ball within 18, a style other than 3 and an AI that is not busy.
bool ball_near_and_free(const Setup& s) {
    const float offset = call_game<float>(kBallOffsetAbs, s.player);
    return kShortOffset > offset && load<int8_t>(s.ai + kAiStyle) != kStyleFar && !ai_busy(s);
}

// A profile refined by the second reference record: a height below 15 with a rise below 10 takes the next one.
uint32_t profile_by_height(const Setup& s, uint32_t chosen) {
    if (kLowHeight > load<float>(load<uint32_t>(s.world() + kWorldReferenceB) + kReferenceHeight) &&
        kLowRise > load<float>(load<uint32_t>(s.world() + kWorldReferenceB) + kReferenceRise))
        chosen += kProfileSize;
    s.set_kind(kKindHeight);
    return chosen;
}

// Animations 89-94, 118, 119, 122, 123: the heading spread, the first target, the pass state code, or the ball's
// distance and the AI's state.
uint32_t choose_turning(const Setup& s) {
    if (load<int8_t>(s.ai + kAiAlert) == 0) return profile_by_heading_spread(s);

    if (load<uint32_t>(s.record + kRecordFirstTarget) != 0) {
        const uint32_t teamCode = load<float>(s.player + kPlayerX) > 0.0f ? kTeamCodeRight : kTeamCodeLeft;
        if (load<int8_t>(s.team + teamCode) == kTeamCodeAim) {
            // The original's abs() evaluates the heading twice: the sign of the first, the size of the second.
            const int16_t first = heading_difference(heading_to_target_point(s), load<int16_t>(s.ai + kAiAimHeading));
            const int16_t second = heading_difference(heading_to_target_point(s), load<int16_t>(s.ai + kAiAimHeading));
            if (static_cast<uint16_t>(first >= 0 ? second : -second) < kAimSpreadNarrow) {
                call_game(kPlaceFirstTarget, s.record, s.player);
                return profile(kProfileFirstTarget);
            }
        }
    }

    const uint32_t passState = call_game<uint32_t>(kPassStateCode, s.record, s.player);
    store<uint8_t>(s.record + kRecordPassState, passState);
    if ((passState & 0xFF) != 0) {
        store<uint8_t>(s.record + kRecordPassFlag, 1);
        return profile(load<uint8_t>(kPassStateProfiles + load<uint8_t>(s.record + kRecordPassState)));
    }

    if (classify_action(s) > 1) return profile(kProfileInitial);
    const float offset = call_game<float>(kBallOffsetAbs, s.player);
    if (offset > kFarOffset && load<int8_t>(s.ai + kAiStyle) == kStyleFar) return profile(kProfileFarBall);
    if (load<int8_t>(s.world() + kWorldEventFlag) != 0) return profile(kProfileInitial);
    if (!(kNearOffset > offset) || load<int8_t>(s.ai + kAiStyle) != 0 || ai_busy(s)) return profile(kProfileInitial);
    if (load<int8_t>(s.ai + kAiRole) == kRoleA || load<int8_t>(s.ai + kAiRole) == kRoleB) return profile(kProfileRole);
    if (load<uint32_t>(s.animation + kAnimationOffset) == 0) store<uint32_t>(s.record + kRecordStill, 1);
    return profile(kProfileNearBall);
}

uint32_t setup_turning(const Setup& s) {
    uint32_t chosen = choose_turning(s);
    if (s.lateStart && !is_profile(chosen, {kProfileHold97, kProfileHold110, kProfileHold114, kProfileHold116,
                                            kProfileStepFirst, kProfileStepFirst + 1, kProfileStepLast,
                                            kProfileSpreadFar, kProfileSpreadNear, kProfileSpreadWide}))
        chosen += kProfileSize;
    if (is_profile(chosen, {kProfileStepFirst, kProfileStepFirst + 1, kProfileStepLast}))
        s.set_kind(kKindStep);
    else if (is_profile(chosen, {kProfileHold110, kProfileHold114, kProfileHold116, kProfileHold97}))
        s.set_kind(kKindHold);
    else if (is_profile(chosen, {kProfileFirstTarget, kProfileFirstTargetLate}))
        s.set_kind(kKindTargeted);
    else
        s.set_kind(kKindDefault);
    return chosen;
}

// Animations 120, 124, 151, 152.
uint32_t setup_spread_or_near(const Setup& s) {
    uint32_t chosen = profile(kProfileInitial);
    if (load<int8_t>(s.ai + kAiAlert) == 0)
        chosen = profile_by_heading_spread(s);
    else if (ball_near_and_free(s))
        chosen = profile(kProfileNearBall);
    if (s.lateStart && !is_profile(chosen, {kProfileSpreadFar, kProfileSpreadNear, kProfileSpreadWide}))
        chosen += kProfileSize;
    s.set_kind(kKindDefault);
    return chosen;
}

// Animations 121, 125, 148, 150.
uint32_t setup_near(const Setup& s) {
    store<uint32_t>(s.record + kRecordFlag228, 1);
    const uint32_t chosen = ball_near_and_free(s) ? profile(kProfileNearBall) : profile(kProfileInitial);
    s.set_kind(kKindDefault);
    return s.late(chosen);
}

// Animations 457-459: toward the goal line when the ball is wide and the side's slot code is 2 and a goal-line
// target exists (it becomes the side's target point); otherwise by the AI style.
uint32_t setup_goal_line(const Setup& s, const GuestFrame& frame) {
    uint32_t chosen;
    const uint32_t ball = load<uint32_t>(s.world() + kWorldBall);
    if (std::fabs(load<float>(ball + kBallZ)) > kBallWideZ &&
        call_game<int32_t>(kSlotCodeIsTwo, static_cast<uint32_t>(s.side()),
                           load<float>(load<uint32_t>(s.world() + kWorldBall) + kBallX),
                           load<float>(load<uint32_t>(s.world() + kWorldBall) + kBallZ)) != 0 &&
        call_game<int32_t>(kGoalLineTarget, s.record, s.player, frame[kLocalTargetX], frame[kLocalTargetZ]) != 0) {
        store<float>(s.side_entry() + kEntryTargetX, load<float>(frame[kLocalTargetX]));
        store<float>(s.side_entry() + kEntryTargetZ, load<float>(frame[kLocalTargetZ]));
        chosen = s.late(profile(kProfileGoalLine));
        s.set_kind(kKindTargeted);
    } else {
        chosen = profile(kProfileWideBall);
        if (load<int8_t>(s.ai + kAiStyle) >= kStyleStrong)
            chosen += kProfileSize;
        else if (load<int8_t>(s.ai + kAiStyle) == 0)
            chosen += 2 * kProfileSize;
        s.set_kind(kKindDefault);
    }
    s.set_actor();
    return chosen;
}

// Animations 128-135, 140, 141: after placing the first target, the turn toward it relative to the animation's
// turn decides: between 4095 and 16383 the goal-line profile, else the first-target one.
uint32_t setup_first_target(const Setup& s) {
    uint32_t turn = load<uint32_t>(s.animation + kAnimationTurn);
    if (s.mirrored()) turn = -turn;
    const uint32_t aim = static_cast<uint16_t>(load<uint32_t>(s.ai + kAiBaseHeading) + turn);
    call_game(kPlaceFirstTarget, s.record, s.player);
    const int16_t difference = static_cast<int16_t>(heading_difference(heading_to_target_point(s), aim) + turn);
    const bool sideways = spread(difference) > kTurnSpreadMin && spread(difference) < kTurnSpreadMax;
    const uint32_t chosen = s.late(profile(sideways ? kProfileGoalLine : kProfileFirstTarget));
    s.set_kind(kKindTargeted);
    s.set_actor();
    return chosen;
}

// Animations 84-86: a wide player whose heading is inside the 22.5 arc, else the wide-side profile.
uint32_t setup_wide(const Setup& s) {
    if (std::fabs(load<float>(s.player + kPlayerZ)) > kPlayerWideZ &&
        call_game<int32_t>(kAngleInsideArc, s.team, load<uint32_t>(s.record + kRecordHeading),
                           load<float>(s.player + kPlayerZ), kWideArc) != 0) {
        s.set_kind(kKindWideArc);
        return profile(kProfileWideArc);
    }
    s.set_kind(kKindWideSide);
    return s.late(profile(kProfileWideSide));
}

// Any other animation: by the action class, with the window kind when the heading is within the profile window
// and the focus is not the near kind.
uint32_t setup_default(const Setup& s) {
    const uint32_t chosen = profile(strong_class(s) ? kProfileClassStrong : kProfileClassPlain);
    const bool window = call_game<int32_t>(kHeadingWithinWindow, s.player) != 0 &&
                        load<uint8_t>(load<uint32_t>(s.context.address + kCtxFocus) + kFocusKind) != kFocusKindNear;
    s.set_kind(window ? kKindWindow : kKindPlain);
    return s.late(chosen);
}

uint32_t fixed(const Setup& s, uint32_t number, uint8_t kind) {
    s.set_kind(kind);
    return profile(number);
}

uint32_t fixed_late(const Setup& s, uint32_t number, uint8_t kind) {
    s.set_kind(kind);
    return s.late(profile(number));
}

}  // namespace

uint32_t action_setup_main(uint32_t record, uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;  // the original saves MACL around its multiplications
    const GuestFrame frame(kFrameBytes);
    const uint32_t entry = record + multiply_u16(load<uint8_t>(record + kRecordEntryIndex), kEntrySize);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int16_t animationId = load<int16_t>(player + kPlayerAnimation);
    const uint32_t team =
        load<uint32_t>(context.address + kCtxTeams + 4 * signed_index(load<int8_t>(player + kPlayerSide)));
    const uint32_t animation =
        load<uint32_t>(load<uint32_t>(context.address + kCtxObjects) + 4 * static_cast<uint32_t>(animationId));
    const Setup s{context,
                  record,
                  player,
                  ai,
                  team,
                  animation,
                  entry,
                  load<uint32_t>(record + kRecordLateStart) != 0,
                  static_cast<uint8_t>(load<int8_t>(ai + kAiStyle))};

    s.set_kind(kKindDefault);
    uint32_t offset = load<uint32_t>(s.animation + kAnimationOffset);
    if (s.mirrored()) offset = -offset;
    store<uint32_t>(record + kRecordHeading, static_cast<uint16_t>(offset + load<uint32_t>(ai + kAiBaseHeading)));

    switch (animationId) {
        case 95:
        case 96:
        case 97:
        case 98:
        case 99:
        case 100: return fixed_late(s, kProfileGroup95, kKindDefault);
        case 89:
        case 90:
        case 91:
        case 92:
        case 93:
        case 94:
        case 118:
        case 119:
        case 122:
        case 123: return setup_turning(s);
        case 120:
        case 124:
        case 151:
        case 152: return setup_spread_or_near(s);
        case 121:
        case 125:
        case 148:
        case 150: return setup_near(s);
        case 457:
        case 458:
        case 459: return setup_goal_line(s, frame);
        case 429:
        case 430:
        case 431: {
            const uint32_t chosen = fixed(s, kProfileGroup429, kKindLoose);
            s.set_actor();
            return chosen;
        }
        case 128:
        case 129:
        case 130:
        case 131:
        case 132:
        case 133:
        case 134:
        case 135:
        case 140:
        case 141: return setup_first_target(s);
        case 442: return fixed(s, kProfileGroup442, kKindDefault);
        case 418: return fixed(s, kProfileGroup418, kKindDefault);
        // Fixed profiles in two runs of five.
        case 181:
        case 220: return fixed(s, kProfileFixedFirst + 0, kKindFixed);
        case 182:
        case 223:
        case 224: return fixed(s, kProfileFixedFirst + 1, kKindFixed);
        case 183:
        case 227:
        case 228: return fixed(s, kProfileFixedFirst + 2, kKindFixed);
        case 184:
        case 231:
        case 232: return fixed(s, kProfileFixedFirst + 3, kKindFixed);
        case 185:
        case 234: return fixed(s, kProfileFixedFirst + 4, kKindFixed);
        case 192:
        case 236: return fixed(s, kProfileFixedSecond + 0, kKindFixed);
        case 193:
        case 239:
        case 240: return fixed(s, kProfileFixedSecond + 1, kKindFixed);
        case 194:
        case 243:
        case 244: return fixed(s, kProfileFixedSecond + 2, kKindFixed);
        case 195:
        case 247:
        case 248: return fixed(s, kProfileFixedSecond + 3, kKindFixed);
        case 196:
        case 250:
        case 907: return fixed(s, kProfileFixedSecond + 4, kKindFixed);
        // Profiles refined by the height, every second one in two runs of five.
        case 187:
        case 219: return profile_by_height(s, profile(kProfileHeightFirst + 0));
        case 188:
        case 221:
        case 222: return profile_by_height(s, profile(kProfileHeightFirst + 2));
        case 189:
        case 225:
        case 226: return profile_by_height(s, profile(kProfileHeightFirst + 4));
        case 190:
        case 229:
        case 230: return profile_by_height(s, profile(kProfileHeightFirst + 6));
        case 191:
        case 233:
        case 908: return profile_by_height(s, profile(kProfileHeightFirst + 8));
        case 197:
        case 198:
        case 235:
        case 237:
        case 238: return profile_by_height(s, profile(kProfileHeightSecond + 0));
        case 199:
        case 241:
        case 242: return profile_by_height(s, profile(kProfileHeightSecond + 2));
        case 200:
        case 245:
        case 246: return profile_by_height(s, profile(kProfileHeightSecond + 4));
        case 201:
        case 249: return profile_by_height(s, profile(kProfileHeightSecond + 6));
        case 214:
        case 215:
        case 216:
        case 217:
        case 218:
            if (animationId == 218) return fixed(s, kProfileGroup218, kKindHeight);
            return profile_by_height(s, profile(animationId == 217 ? kProfileHeightFirst + 4 : kProfileGroup214));
        case 87:
        case 88: return fixed(s, kProfileGroup87, kKindFixed);
        case 102:
        case 103:
        case 106: return fixed(s, strong_class(s) ? kProfileClassStrong : kProfileWeakClass, kKindPlain);
        case 71:
        case 72:
        case 73:
        case 75:
        case 76:
        case 109:
        case 110:
        case 316: return fixed_late(s, kProfileStanding, kKindPlain);
        case 104:
        case 105:
        case 107:
            store<uint32_t>(record + kRecordFlag232, 1);
            return fixed_late(s, strong_class(s) ? kProfileClassStrongB : kProfileClassPlainB, kKindPlain);
        case 79:
        case 80:
        case 81:
        case 82:
        case 83: return fixed(s, kProfileStep, kKindPlain);
        case 455:
        case 456: return fixed_late(s, kProfileGroup455, kKindPlain);
        case 863: return fixed(s, kProfileGroup863, kKindPlain);
        case 862: return fixed(s, kProfileGroup862, kKindDefault);
        case 84:
        case 85:
        case 86: return setup_wide(s);
        case 144:
        case 145:
        case 146:
        case 147: return fixed_late(s, kProfileGroup144, kKindPlain);
        case 111: return fixed_late(s, kProfileGroup111, kKindPlain);
        case 688:
        case 689: return fixed(s, kProfileGroup688, kKindDefault);
        default: return setup_default(s);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AEA2C, ball_action_setup_main, game::player::action_setup_main)
