// Whether a player may go for the ball this frame: the gates of the match state, the owner record and the ball's
// path.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Match context words.
constexpr uint32_t kCtxWorld = 0x04, kCtxState = 0x08, kCtxTouch = 0x14, kCtxPhase = 0x18, kCtxTeams = 0x4C;
constexpr uint32_t kCtxClock = 0x34, kCtxObjects = 0x38;

// Player record.
constexpr uint32_t kPlayerSlot = 0x0C;   // s8: the player's side/slot code, compared with match state words
constexpr uint32_t kPlayerTeam = 0x0E;   // s8: index into the context's team array
constexpr uint32_t kPlayerObject = 0x44;  // s16: index into the context's object array
constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
constexpr uint32_t kPlayerPreviousX = 0x47C, kPlayerPreviousZ = 0x484;  // second x/z pair (an earlier position?)

// World record.
constexpr uint32_t kWorldBallNow = 0x3898, kWorldBallBefore = 0x389C;  // pointers to the ball's two samples
constexpr uint32_t kWorldFlag = 0x3958;                                // s8 flag
constexpr uint32_t kSampleX = 8, kSampleZ = 16, kSampleValue = 20;     // floats of a ball sample

constexpr uint32_t kSegmentsCross =
    0x0C109C4A;  // math_segments_cross(ax, az, bx, bz, cx, cz, dx, dz) -> 1 when crossing
constexpr uint32_t kListScanA = 0x0C0E51EA;      // player_list_a_first_byte(slot) -> first byte of the event entry
constexpr uint32_t kMotionGate = 0x0C062E94;     // ai_heading_window_check(owner + 0x274, player) -> 0 when blocked

}  // namespace

// 1 when the player may go for the ball, 0 when not. The tests, in the original's order:
//  * the team side byte (+60 when the reference x - the ball's while the clock mode is 7 or the player's object kind
//    is 50, else the player's own - is positive, +61 otherwise) must not be 3;
//  * an owner flagged +104 is held back while the world flag is clear and the clock mode is not 7;
//  * the match state's word +60 must be -2 (anyone) or the player's slot; while the world flag is clear and the
//    state's +80 is not -2, byte 38 of the touch record's 44-byte row number +88 must not name +80;
//  * owners flagged +556 pass when the state's +204 is the player's slot or (touch record byte +127 being -2) the
//    player's event entry is 9; owners flagged +756 pass unless their object kind is 7 and ai_heading_window_check refuses;
//  * phase byte +10 of the context's +0x18 record: 2, 3, 4 refuse; 5, 6 (or 7 in clock mode 9, step 4) pass for the
//    team whose index is the record's byte +8;
//  * object kinds 45-47, 51-53, 27, 28, 50, 54, 61, 62 pass; kinds 2, 6, 8, 10, 13 compare the ball's float +20
//    with 2.78 and, unless the player's move crossed the ball's path, pass only with the owner's +148 at most 2;
//    other kinds take thresholds 1.5, 5 or 10 on the owner's +148 depending on the ball, the owner's +152 and the
//    world flag.
int32_t may_go_for_ball(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // three saved registers, the return address, MACL and 16 bytes of locals
    constexpr uint32_t kTeamSideAhead = 60, kTeamSideBehind = 61;
    constexpr uint32_t kOwnerHeld = 104, kOwnerSpecial = 556, kOwnerGated = 756, kOwnerGateRecord = 628;
    constexpr uint32_t kOwnerDistance = 148, kOwnerReach = 152;
    constexpr uint32_t kStateSlot = 60, kStateEntry = 80, kStateRow = 88, kStatePossession = 204;
    constexpr uint32_t kTouchRowSize = 44, kTouchRowByte = 38, kTouchFlag = 127;  // 44-byte rows of the touch record
    constexpr uint32_t kPhaseTeam = 8, kPhaseCode = 10;
    constexpr uint32_t kClockMode = 16, kClockStep = 20;
    constexpr uint32_t kObjectKind = 17;
    constexpr int32_t kAnySlot = -2, kSideBlocked = 3, kEventPass = 9;
    const float kBallLimit = 0x1.638E36p+1f;  // 2.7777774 (0x4031C71B)
    const float kReachNear = 1.5f, kReachClose = 2.0f, kReachMid = 5.0f, kReachFar = 10.0f;

    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t owner = load<uint32_t>(player + Player::kTeamPointer);
    const int32_t objectIndex = load<int16_t>(player + kPlayerObject);
    const uint32_t objects = load<uint32_t>(context.address + kCtxObjects);
    const uint32_t object = load<uint32_t>(objects + 4 * static_cast<uint32_t>(objectIndex));
    const auto clock_word = [&](uint32_t offset) {
        return static_cast<int32_t>(load<int16_t>(load<uint32_t>(context.address + kCtxClock) + offset));
    };
    const auto world = [&]() { return load<uint32_t>(context.address + kCtxWorld); };
    const auto world_flag = [&]() { return load<int8_t>(world() + kWorldFlag); };
    const auto state = [&]() { return load<uint32_t>(context.address + kCtxState); };
    const auto slot = [&]() { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot))); };
    const auto team_index = [&]() {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeam)));
    };
    const auto kind = [&]() { return static_cast<uint32_t>(load<uint8_t>(object + kObjectKind)); };

    float referenceX;
    if (clock_word(kClockMode) == 7 || kind() == 50) {
        referenceX = load<float>(load<uint32_t>(world() + kWorldBallNow) + kSampleX);
    } else {
        referenceX = load<float>(player + kPlayerX);
    }
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * team_index());
    const int8_t side = load<int8_t>(team + (referenceX > 0.0f ? kTeamSideAhead : kTeamSideBehind));
    if (side == kSideBlocked) return 0;

    if (load<int8_t>(owner + kOwnerHeld) == 1 && world_flag() == 0 && clock_word(kClockMode) != 7) return 0;

    const int32_t stateSlot = static_cast<int32_t>(load<uint32_t>(state() + kStateSlot));
    if (stateSlot != kAnySlot && static_cast<uint32_t>(stateSlot) != slot()) return 0;
    if (world_flag() == 0 && static_cast<int32_t>(load<uint32_t>(state() + kStateEntry)) != kAnySlot) {
        const uint32_t touch = load<uint32_t>(context.address + kCtxTouch);
        const uint32_t rowIndex = load<uint32_t>(state() + kStateRow);
        const uint32_t row = touch + multiply_32(kTouchRowSize, rowIndex);
        const uint32_t named = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kTouchRowByte)));
        if (named == load<uint32_t>(state() + kStateEntry)) return 0;
    }

    if (load<int8_t>(owner + kOwnerSpecial) == 1) {
        if (load<uint32_t>(state() + kStatePossession) == slot()) return 1;
        if (load<int8_t>(load<uint32_t>(context.address + kCtxTouch) + kTouchFlag) == kAnySlot) {
            const int8_t event = static_cast<int8_t>(call_game<uint32_t>(kListScanA, slot()));
            if (event == kEventPass) return 1;
        }
    }
    if (load<int8_t>(owner + kOwnerGated) == 1) {
        if (kind() != 7) return 1;
        if (call_game<uint32_t>(kMotionGate, owner + kOwnerGateRecord, player) == 0) return 0;
    }

    const uint32_t phase = load<uint32_t>(context.address + kCtxPhase);
    const uint32_t code = load<uint8_t>(phase + kPhaseCode);
    if (code == 2 || code == 3 || code == 4) return 0;
    if (code == 5 || code == 6) {
        if (load<uint8_t>(load<uint32_t>(context.address + kCtxPhase) + kPhaseTeam) == team_index()) return 1;
    } else if (code == 7) {
        if (clock_word(kClockMode) == 9 && clock_word(kClockStep) == 4 &&
            load<uint8_t>(load<uint32_t>(context.address + kCtxPhase) + kPhaseTeam) == team_index()) {
            return 1;
        }
    }

    const uint32_t objectKind = kind();
    switch (objectKind) {
        case 45:
        case 46:
        case 47:
        case 51:
        case 52:
        case 53:
        case 27:
        case 28:
        case 50:
        case 54:
        case 61:
        case 62: return 1;
        default: break;
    }
    const auto owner_distance = [&]() { return load<float>(owner + kOwnerDistance); };
    // The thresholds shared by the "crossed" and "reaching" outcomes.
    const auto crossed_limit = [&]() {
        if (world_flag() == 1) return owner_distance() > kReachFar ? 0 : 1;
        return owner_distance() > kReachMid ? 0 : 1;
    };
    if (objectKind == 2 || objectKind == 6 || objectKind == 8 || objectKind == 10 || objectKind == 13) {
        const float ballValue = load<float>(load<uint32_t>(world() + kWorldBallNow) + kSampleValue);
        if (!(kBallLimit > ballValue)) {
            const uint32_t now = load<uint32_t>(world() + kWorldBallNow);
            const uint32_t before = load<uint32_t>(world() + kWorldBallBefore);
            const int32_t crossed = call_game<int32_t>(
                kSegmentsCross, load<float>(before + kSampleX), load<float>(before + kSampleZ),
                load<float>(now + kSampleX), load<float>(now + kSampleZ), load<float>(player + kPlayerPreviousX),
                load<float>(player + kPlayerPreviousZ), load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
            if (crossed == 1) return crossed_limit();
        }
        return owner_distance() > kReachClose ? 0 : 1;
    }

    const float ballValue = load<float>(load<uint32_t>(world() + kWorldBallNow) + kSampleValue);
    if (kBallLimit > ballValue) return owner_distance() > kReachNear ? 0 : 1;
    if (load<float>(owner + kOwnerReach) > owner_distance()) return crossed_limit();
    if (world_flag() == 1) return 0;
    return owner_distance() > kReachNear ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F8188, player_may_go_for_ball, game::player::may_go_for_ball)
