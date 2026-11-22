// The side code of a ball entry: 3 while the match state's +112 already holds 3, otherwise 2 ("none") unless a
// side is found. Mode 0 looks at the attacking team's holder (the team record's +824 names it): with the ball
// heading (sub_0c0b140c) inside one of two windows chosen by the teams' +836 / +876 lines and close to the
// direction from the ball to the holder, it records the holder pair (+116 / +117) and returns the attacking team's
// index. Any other mode returns the side of the first recorded player when it is ahead of the second along x.
// What the lines and windows stand for in the match is not established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBallHeading = 0x0C0B140C;   // ball_entry_heading(record) -> heading from the ball to the target

// Saved r11..r13 and pr, plus 16 bytes of locals.
constexpr uint32_t kFrameBytes = 3 * 4 + 4 + 16;

// The match context (r14).
constexpr uint32_t kCtxDirection = 0;  // word: the direction routine (dx, dz) -> 16-bit angle
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxState = 8;
constexpr uint32_t kCtxBallRecord = 20;
constexpr uint32_t kCtxClock = 52;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kClockStage = 18;      // s16

// The match state.
constexpr uint32_t kStateAttacking = 28;  // word: team index
constexpr uint32_t kStateOther = 36;      // word: team index (0 or 1 in the tests below)
constexpr uint32_t kStateSideCode = 112;  // word
constexpr uint32_t kStateFirst = 116, kStateSecond = 117;  // s8: player indices of the recorded pair

// A team record.
constexpr uint32_t kTeamHolder = 824;     // word: player index (its low byte is recorded)
constexpr uint32_t kTeamLineA = 836;      // float
constexpr uint32_t kTeamPartner = 852;    // byte: player index recorded with the holder
constexpr uint32_t kTeamLineB = 876;      // float

constexpr uint32_t kPlayerSide = 14;      // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr int32_t kCodeNone = 2, kCodeKept = 3;
constexpr int8_t kNoPlayer = -2;
constexpr int16_t kStageBlockedA = 4, kStageBlockedB = 3;
constexpr float kLineMargin = 0.5f;
constexpr float kLineLimit = 1.0f;
// Heading windows: (40958, 57346) for the first side, (8190, 16386) for the second; the ball heading must also be
// within 6371 of the direction to the holder.
constexpr int32_t kWindowALow = 40958, kWindowAHigh = 57346;
constexpr int32_t kWindowBLow = 8190, kWindowBHigh = 16386;
constexpr uint32_t kHolderWindow = 6371;

uint32_t state(ContextPointer context) { return load<uint32_t>(context.address + kCtxState); }
uint32_t team(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * index);
}
uint32_t attacking_team(ContextPointer context) {
    return team(context, load<uint32_t>(state(context) + kStateAttacking));
}
uint32_t other_team(ContextPointer context) { return team(context, load<uint32_t>(state(context) + kStateOther)); }
uint32_t player(ContextPointer context, int32_t index) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * index);
}
int32_t ball_heading(ContextPointer context) {
    return call_game<int32_t>(kBallHeading, load<uint32_t>(context.address + kCtxBallRecord));
}

// Modes other than 0: the side of the first recorded player when it leads the second toward that side's end.
int32_t side_of_recorded_pair(ContextPointer context) {
    const uint32_t record = state(context);
    const uint32_t first = player(context, load<int8_t>(record + kStateFirst));
    const uint32_t second = player(context, load<int8_t>(record + kStateSecond));
    const int8_t side = load<int8_t>(first + kPlayerSide);
    if (side == 0 && load<float>(first + kPlayerX) > load<float>(second + kPlayerX)) {
        return load<int8_t>(first + kPlayerSide);
    }
    if (side == 1 && load<float>(second + kPlayerX) > load<float>(first + kPlayerX)) {
        return load<int8_t>(first + kPlayerSide);
    }
    return kCodeNone;
}

}  // namespace

// ball_entry_side_code @0C0AD9C8 (mode u8, target s8, actor s8) -> 3, 2, a side or a team index. In mode 0 the
// target, when there is one, must be the holder and the actor must not be; clock stages 3 and 4 block it.
int32_t entry_side_code(uint32_t mode, uint32_t targetArgument, uint32_t actorArgument, ContextPointer context) {
    // The original keeps the two indices as bytes on its stack and reads them back sign-extended.
    const int8_t target = static_cast<int8_t>(targetArgument);
    const int8_t actor = static_cast<int8_t>(actorArgument);
    const GuestFrame frame(kFrameBytes);

    if (load<uint32_t>(state(context) + kStateSideCode) == static_cast<uint32_t>(kCodeKept)) return kCodeKept;
    if ((mode & 0xFF) != 0) return side_of_recorded_pair(context);

    const uint32_t holderIndex = load<uint32_t>(attacking_team(context) + kTeamHolder);
    const uint32_t holder = player(context, static_cast<int32_t>(holderIndex));
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
    const float dz = load<float>(holder + kPlayerZ) - load<float>(ball + kBallZ);
    const float dx = load<float>(holder + kPlayerX) - load<float>(ball + kBallX);
    const uint32_t toHolder =
        call_game<uint32_t>(load<uint32_t>(context.address + kCtxDirection), dx, dz) & 0xFFFF;

    // The first window: team 0 is the other side, its +876 line (less 0.5) beyond the attacking team's +836, which
    // is below -1.
    bool inWindow = false;
    const uint32_t otherIndex = load<uint32_t>(state(context) + kStateOther);
    if (otherIndex == 0 &&
        load<float>(team(context, otherIndex) + kTeamLineB) + -kLineMargin >
            load<float>(attacking_team(context) + kTeamLineA) &&
        -kLineLimit > load<float>(attacking_team(context) + kTeamLineA)) {
        inWindow = ball_heading(context) > kWindowALow && ball_heading(context) < kWindowAHigh;
    }
    // The second window: team 1 is the other side, the mirror image of the first.
    if (!inWindow) {
        if (load<uint32_t>(state(context) + kStateOther) != 1) return kCodeNone;
        const float otherLine = load<float>(other_team(context) + kTeamLineB) + kLineMargin;
        if (!(load<float>(attacking_team(context) + kTeamLineA) > otherLine)) return kCodeNone;
        if (!(load<float>(attacking_team(context) + kTeamLineA) > kLineLimit)) return kCodeNone;
        if (ball_heading(context) >= kWindowBHigh) return kCodeNone;
        if (!(ball_heading(context) > kWindowBLow)) return kCodeNone;
    }

    // The ball heading close to the holder's direction (computed twice; the second difference takes the first's
    // sign, as the original does).
    const int32_t first = static_cast<int16_t>(ball_heading(context) - toHolder);
    const int32_t second = static_cast<int16_t>(ball_heading(context) - toHolder);
    if ((static_cast<uint32_t>(first >= 0 ? second : -second) & 0xFFFF) >= kHolderWindow) return kCodeNone;

    if (target != kNoPlayer && target != static_cast<int32_t>(load<uint32_t>(attacking_team(context) + kTeamHolder))) {
        return kCodeNone;
    }
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockStage) == kStageBlockedA) return kCodeNone;
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockStage) == kStageBlockedB) return kCodeNone;
    if (actor == static_cast<int32_t>(load<uint32_t>(attacking_team(context) + kTeamHolder))) return kCodeNone;

    const uint32_t record = state(context);
    const uint32_t attacking = load<uint32_t>(record + kStateAttacking);
    store<uint8_t>(record + kStateFirst, load<uint8_t>(team(context, attacking) + kTeamHolder));
    const uint32_t recordAgain = state(context);
    store<uint8_t>(recordAgain + kStateSecond,
                   load<uint8_t>(team(context, load<uint32_t>(recordAgain + kStateOther)) + kTeamPartner));
    return static_cast<int32_t>(attacking);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AD9C8, ball_entry_side_code, game::player::entry_side_code)
