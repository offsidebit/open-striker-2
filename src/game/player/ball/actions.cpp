// Ball action requests raised from the player code: the pose update that hands the ball over and the close-range
// check of a non-active player.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// ball_set_action_request(owner record, parameter block, parameter, code): records an action request for the ball.
constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;

constexpr uint32_t kPlayerOwner = 3328;     // word: owner record
constexpr uint32_t kPlayerSide = 14;        // s8: index into the context's team table
constexpr uint32_t kPlayerValueX = 1136;    // float
constexpr uint32_t kPlayerValueZ = 1144;    // float
constexpr uint32_t kOwnerTarget = 500;      // word: slot of the player the owner targets, -2 for none
constexpr int32_t kNoTarget = -2;
constexpr uint32_t kCtxModeRecord = 52;     // word: record with the match mode (s16 at +16) and the frame counter (+32)
constexpr uint32_t kModeValue = 16, kModeFrame = 32;

}  // namespace

// Answers a handover during mode 16 (before frame 540): when the owner has a target player and one of the two owners
// is in the states 6 or 7, both owners get the same ball action request (code 5), with the parameter block and value
// chosen by the team's list flag (+192) and the frame parity. The second request is a tail call.
void answer_handover(uint32_t player, ContextPointer context) {
    constexpr int32_t kModeHandover = 16;
    constexpr int32_t kFrameLimit = 540;
    constexpr uint32_t kOwnerState = 484;       // word: state code, 6 and 7 are the handover states
    constexpr uint32_t kBlockEvenA = 0x0C139C40, kBlockOddA = 0x0C139C20;  // used when the flag is clear
    constexpr uint32_t kBlockEvenB = 0x0C139DE0, kBlockOddB = 0x0C139D10;  // used when the flag is set
    constexpr uint32_t kValueA = 13, kValueB = 15;
    constexpr uint32_t kRequestCode = 5;
    constexpr uint32_t kSavedBytes = 20;  // four saved registers and the return address

    const MatchContext ctx(context);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const uint32_t modeRecord = load<uint32_t>(context.address + kCtxModeRecord);
    if (load<int16_t>(modeRecord + kModeValue) != kModeHandover) return;
    if (static_cast<int32_t>(load<uint32_t>(modeRecord + kModeFrame)) > kFrameLimit) return;
    const int32_t targetSlot = static_cast<int32_t>(load<uint32_t>(owner + kOwnerTarget));
    if (targetSlot == kNoTarget) return;

    const uint32_t otherPlayer = ctx.player(static_cast<int32_t>(load<uint32_t>(owner + kOwnerTarget)));
    const uint32_t other = load<uint32_t>(otherPlayer + kPlayerOwner);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
    const bool odd = (load<uint32_t>(modeRecord + kModeFrame) & 1) != 0;
    uint32_t block;
    uint32_t value;
    if (load<int8_t>(team + kTeamListFlag) == 0) {
        block = odd ? kBlockOddA : kBlockEvenA;
        value = kValueA;
    } else {
        block = odd ? kBlockOddB : kBlockEvenB;
        value = kValueB;
    }
    const int32_t ownerState = static_cast<int32_t>(load<uint32_t>(owner + kOwnerState));
    const int32_t otherState = static_cast<int32_t>(load<uint32_t>(other + kOwnerState));
    if (ownerState != 7 && ownerState != 6 && otherState != 7 && otherState != 6) return;
    {
        const GuestFrame frame(kSavedBytes);
        call_game<void>(kSetActionRequest, owner, block, value, kRequestCode);
    }
    tail_call_game<void>(kSetActionRequest, other, block, value, kRequestCode);
}

// While the match is in mode 10 (before frame 870) and the player is not on the active player's side, a non-active
// player standing within 4 units of the active player's owner point raises request 21 (parameter block
// 0x0C1398A0, code 6) for its owner and nudges the owner's point (+512/+516) a few units from its own, clearing +520
// and recording the active slot at +504.
void request_close_to_active(uint32_t player, ContextPointer context) {
    constexpr uint32_t kStateActive = 176;      // word in the match state: slot of the active player, -2 for none
    constexpr uint32_t kCtxPhaseRecord = 28;    // word: record whose byte +204 is a phase code
    constexpr uint32_t kPhaseByte = 204;
    constexpr uint32_t kOwnerPointX = 512, kOwnerPointZ = 516, kOwnerPointY = 520, kOwnerActive = 504;
    constexpr uint8_t kPhaseSkipped = 10;
    constexpr int32_t kModeClose = 10;
    constexpr int32_t kFrameLimit = 870;
    constexpr uint32_t kRequestBlock = 0x0C1398A0;
    constexpr uint32_t kRequestParam = 21, kRequestCode = 6;
    const float kEpsilon = float_from_bits(0x33D6BF94);  // 1e-7
    constexpr float kCloseDistance = 4.0f;
    constexpr uint32_t kSavedBytes = 16;  // three saved registers and the return address

    const MatchContext ctx(context);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const uint32_t state = ctx.state();
    const uint32_t activeOwner = load<uint32_t>(ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateActive))) +
                                                kPlayerOwner);
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxPhaseRecord) + kPhaseByte) == kPhaseSkipped) return;
    if (static_cast<int32_t>(load<uint32_t>(state + kStateActive)) == kNoTarget) return;
    const int8_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t activePlayer = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateActive)));
    if (load<int8_t>(activePlayer + kPlayerSide) == side) return;
    const uint32_t modeRecord = load<uint32_t>(context.address + kCtxModeRecord);
    if (load<int16_t>(modeRecord + kModeValue) != kModeClose) return;
    if (static_cast<int32_t>(load<uint32_t>(modeRecord + kModeFrame)) > kFrameLimit) return;

    const float dx = load<float>(activeOwner + kOwnerPointX) - load<float>(player + kPlayerValueX);
    const float dz = load<float>(activeOwner + kOwnerPointZ) - load<float>(player + kPlayerValueZ);
    const float dz2 = dz * dz;
    const float sumSquares = dx * dx + dz2;
    const float distance = kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
    if (distance > kCloseDistance) return;

    {
        const GuestFrame frame(kSavedBytes);
        call_game<void>(kSetActionRequest, owner, kRequestBlock, kRequestParam, kRequestCode);
    }
    const float offsetX = load<int8_t>(player + kPlayerSide) == 0 ? 5.0f : -5.0f;
    store<float>(owner + kOwnerPointX, load<float>(player + kPlayerValueX) + offsetX);
    store<float>(owner + kOwnerPointZ, load<float>(player + kPlayerValueZ) + 3.0f);
    store<uint32_t>(owner + kOwnerPointY, 0);
    store<uint32_t>(owner + kOwnerActive, load<uint32_t>(ctx.state() + kStateActive));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B8372, player_answer_handover, game::player::answer_handover)
VS2_GAME_FUNCTION(0x0C0B9A3C, player_request_close_to_active, game::player::request_close_to_active)
