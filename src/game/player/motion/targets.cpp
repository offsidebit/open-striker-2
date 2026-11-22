// Statistics and target search of the player code.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {

// Counts a ball touch of the team's player into the record's statistics (+936/+940/+944) when the ball is free and
// last touched by the record's team, adding the ball's distance band (0..3, taken from the ball's +8 float) in the
// way that the record's expected band (+920) says; ends by clearing the touch timer +916.
void player_accumulate_stats(uint32_t record, ContextPointer context) {
    constexpr uint32_t kDistanceBand = 0x0C1003FC;  // player_distance_band(player, distance)
    constexpr uint32_t kFrameBytes = 8;             // r13 and pr
    constexpr uint32_t kWorldBall = 14488, kWorldBallOwner = 14756, kWorldLastTouch = 14516;
    constexpr uint32_t kTeamIndex = 1, kLastTouchIndex = 0;
    constexpr uint32_t kBallDistance = 8;           // float in the ball record
    constexpr uint32_t kTouches = 936, kSamples = 940, kBandSum = 944, kExpected = 920, kTimer = 916;
    constexpr uint32_t kNone = 0xFFFFFFFE;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = ctx.team(load<int8_t>(record + kTeamIndex));
    const uint32_t world = ctx.world();
    if (load<uint32_t>(world + kWorldBallOwner) == kNone &&
        load<uint32_t>(world + kWorldLastTouch) ==
            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kLastTouchIndex)))) {
        const float distance = load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallDistance);
        const int32_t band = call_game<int32_t>(kDistanceBand, team, distance);
        store<uint32_t>(record + kTouches, load<uint32_t>(record + kTouches) + 1);
        store<uint32_t>(record + kSamples, load<uint32_t>(record + kSamples) + 1);
        store<uint32_t>(record + kBandSum,
                        load<uint32_t>(record + kBandSum) + static_cast<uint16_t>(static_cast<uint32_t>(band) + 1));
        const int32_t expected = load<int8_t>(record + kExpected);
        if (!(expected >= band)) {
            store<uint32_t>(record + kBandSum, load<uint32_t>(record + kBandSum) +
                                                   static_cast<uint16_t>(static_cast<uint32_t>(band - expected)));
        }
    } else {
        const float distance = load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallDistance);
        const int32_t band = call_game<int32_t>(kDistanceBand, team, distance);
        store<uint32_t>(record + kSamples,
                        load<uint32_t>(record + kSamples) + static_cast<uint16_t>(static_cast<uint32_t>(band) + 1));
        const int32_t expected = load<int8_t>(record + kExpected);
        if (expected > band) {
            store<uint32_t>(record + kSamples, load<uint32_t>(record + kSamples) +
                                                   static_cast<uint16_t>(static_cast<uint32_t>(expected - band)));
        }
    }
    store<uint32_t>(record + kTimer, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1006C6, player_accumulate_stats, game::player::player_accumulate_stats)
