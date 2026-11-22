// Requests written into the player's team record: the four-field request, the pending action of the active player and
// the target-position request.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
// Stores a four-field request in the player's team record (+3328): a word at +496, a float pair at +512/+516 and a
// word at +520.
void player_set_team_request(uint32_t player, uint32_t wordB, uint32_t wordA, float valueA, float valueB) {
    constexpr uint32_t kPlayerTeamRecord = 3328;
    constexpr uint32_t kRequestWordA = 496, kRequestValueA = 512, kRequestValueB = 516, kRequestWordB = 520;
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    store<uint32_t>(team + kRequestWordA, wordA);
    store<float>(team + kRequestValueA, valueA);
    store<float>(team + kRequestValueB, valueB);
    store<uint32_t>(team + kRequestWordB, wordB);
}

// Stores a pending action in the owner record of the active player (the player the match state record names at +176):
// +496 `code`, +512/+516 a point, +520 `argument`; then ORs the owner's 16-bit word at +508 into the global flag word.
void set_pending_action(uint32_t argument, uint32_t code, float x, float y, ContextPointer context) {
    constexpr uint32_t kStateActivePlayer = 176;
    constexpr uint32_t kPlayerOwner = 3328;  // word: owner record
    constexpr uint32_t kOwnerCode = 496, kOwnerX = 512, kOwnerY = 516, kOwnerArgument = 520, kOwnerFlags = 508;
    constexpr uint32_t kPendingFlags = 0x0C2E6774;  // word: pending flag bits
    const MatchContext ctx(context);
    const uint32_t active = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateActivePlayer)));
    const uint32_t owner = load<uint32_t>(active + kPlayerOwner);
    store<uint32_t>(owner + kOwnerCode, code);
    store<float>(owner + kOwnerX, x);
    store<float>(owner + kOwnerY, y);
    store<uint32_t>(owner + kOwnerArgument, argument);
    const uint32_t flags = load<uint16_t>(owner + kOwnerFlags);
    store<uint32_t>(kPendingFlags, load<uint32_t>(kPendingFlags) | flags);
}

// Submits a target-position request for the player (the owner's velocity pair is passed on as the point): mode 4 when
// both components, floats at +464/+468, are within 9.15 of zero, else mode 1; the parameter is the owner's word at
// +520. The result 7 is a constant the original leaves behind.
int32_t request_target_position(uint32_t player) {
    constexpr uint32_t kPlayerOwner = 3328;
    constexpr uint32_t kOwnerVelocityX = 464, kOwnerVelocityZ = 468, kOwnerParameter = 520;
    constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(owner, mode, parameter, x, z)
    constexpr uint32_t kSavedBytes = 12;            // one saved register, the return address and one local
    constexpr int32_t kModeSlow = 4, kModeFast = 1;
    constexpr int32_t kResult = 7;
    const float kLimit = float_from_bits(0x41126666);  // 9.15
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const float x = load<float>(owner + kOwnerVelocityX);
    const float z = load<float>(owner + kOwnerVelocityZ);
    const float magnitudeX = 0.0f > x ? -x : x;
    int32_t mode = kModeFast;
    if (kLimit > magnitudeX) {
        const float magnitudeZ = 0.0f > z ? -z : z;
        if (kLimit > magnitudeZ) mode = kModeSlow;
    }
    const GuestFrame frame(kSavedBytes);
    store<uint8_t>(frame[0], static_cast<uint8_t>(mode));
    call_game<void>(kSetTargetPos, owner, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(mode))),
                    load<uint32_t>(owner + kOwnerParameter), x, z);
    return kResult;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9710, player_set_team_request, game::player::player_set_team_request)
VS2_GAME_FUNCTION(0x0C0B96DC, player_set_pending_action, game::player::set_pending_action)
VS2_GAME_FUNCTION(0x0C0DF8A4, player_request_target_position, game::player::request_target_position)
