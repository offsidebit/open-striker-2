// Checks on whether a following record still has a usable target.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Decides whether a record that follows a player has to look for a new target (1) or can keep going (0).
// The nearest outfield player of each of the two sides listed in the player's bytes +14/+15 is found, in the
// half of the pitch the player stands in; the nearer of the two counts. More than 7 units away always gives 1. From 3
// to 7 units away the direction to that player has to be within 5461 (a twelfth of a turn) of the record's halfword
// +116, otherwise 1. Closer than that, or when the direction fits, the answer is 1 only while the world's word +14504
// equals the player's byte +12 and the match clock (+96 of the state record) is past 540.
int32_t ai_follow_needs_retarget(uint32_t record, ContextPointer context) {
    constexpr uint32_t kNearestInHalf = 0x0C0A27E8;  // (side, out index*, x, z): distance of the nearest player
    constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxPlayers = 196;
    constexpr uint32_t kRecordHeading = 116, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kPlayerSideA = 14, kPlayerSideB = 15, kPlayerTeam = 12;
    constexpr uint32_t kWorldTeamWord = 14504, kStateClock = 96;
    constexpr int32_t kClockLimit = 540, kTurnLimit = 5461;
    constexpr uint32_t kFrameBytes = 28;  // three saved registers, the return address and 12 bytes of locals
    constexpr uint32_t kOutFirst = 0, kOutSecond = 4, kSavedRecord = 8;
    const float kFar = float_from_bits(0x40E00000);   // 7
    const float kNear = float_from_bits(0x40400000);  // 3
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kSavedRecord], record);
    const uint32_t player = load<uint32_t>(record);
    const float x = load<float>(player + kPlayerX), z = load<float>(player + kPlayerZ);
    float nearest = call_game<float>(kNearestInHalf, static_cast<uint32_t>(load<int8_t>(player + kPlayerSideA)),
                                     frame[kOutFirst], x, z);
    const float second = call_game<float>(kNearestInHalf, static_cast<uint32_t>(load<int8_t>(player + kPlayerSideB)),
                                          frame[kOutSecond], load<float>(player + kPlayerX),
                                          load<float>(player + kPlayerZ));
    if (nearest > second) {
        store<uint32_t>(frame[kOutFirst], load<uint32_t>(frame[kOutSecond]));
        nearest = second;
    }
    if (nearest > kFar) return 1;
    if (nearest > kNear) {
        const uint32_t other = load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(frame[kOutFirst]));
        const float dx = load<float>(other + kPlayerX) - load<float>(player + kPlayerX);
        const float dz = load<float>(other + kPlayerZ) - load<float>(player + kPlayerZ);
        const int32_t angle = static_cast<int16_t>(context_angle(context, dx, dz));
        const int32_t heading = load<int16_t>(load<uint32_t>(frame[kSavedRecord]) + kRecordHeading);
        const int32_t turn = static_cast<int16_t>(angle - heading);
        if (static_cast<uint16_t>(turn >= 0 ? turn : -turn) > kTurnLimit) return 1;
    }
    const int32_t teamWord = static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) +
                                                                  kWorldTeamWord));
    if (teamWord != load<int8_t>(player + kPlayerTeam)) return 0;
    return load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateClock) > kClockLimit ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A1C54, ai_follow_needs_retarget, game::player::ai_follow_needs_retarget)
