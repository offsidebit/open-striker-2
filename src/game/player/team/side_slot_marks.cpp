// Marking a side's slots when a set-piece sequence starts (match_sequence_d_wait): the eleven slot states at +324
// say which slots take part, the marked ones get state 7 and a code at +341, and with a non-zero mode the players
// nearest to the ball and to the context's second point get codes of their own.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// player_mark_side_slots(side, mode): mode is a byte - 0 marks only slots in state 1; otherwise slots in any state
// above 0 are marked. A slot in state 2 is marked only when the side's point (+36, +40) is more than 20 from the
// team's goal (team float +72 times 52.5, z 0). A marked slot gets state 7 and code 6 (mode 1) or 1. With a
// non-zero mode, the other team's (+9) player nearest to the ball and the one nearest to the point at context +20
// record +88 (skipping the first) get codes 14 and 10 when their own slot (player byte +13) is marked.
void mark_side_slots(uint32_t side, uint32_t modeArgument, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;   // r8..r13, fr12, pr and 8 bytes of locals
    constexpr uint32_t kNearestMember = 0x0C0E1AA0;   // team_find_nearest_member(team, flag, x, z) -> number or -2
    constexpr uint32_t kNearestExcept = 0x0C0E1B1A;   // team_find_nearest_excl1(team, skipped, flag, x, z)

    constexpr uint32_t kSideTeam = 8, kSideOtherTeam = 9;    // u8
    constexpr uint32_t kSidePointX = 36, kSidePointZ = 40;
    constexpr uint32_t kSlotStates = 324, kSlotCodes = 341, kSlotCount = 11;
    constexpr uint32_t kTeamGoalSide = 72;                   // float: +1 or -1
    constexpr float kHalfLength = 52.5f;
    constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // the game's 1e-7 (0x33D6BF94)
    constexpr float kFarFromGoal = 20.0f;
    constexpr uint8_t kStateChosen = 1, kStateIfFar = 2, kStateMarked = 7;
    constexpr uint8_t kCodeModeOne = 6, kCodeOther = 1, kCodeNearestBall = 14, kCodeNearestPoint = 10;
    constexpr uint32_t kContextWorld = 4, kContextPoints = 20, kPointsSecond = 88;
    constexpr uint32_t kWorldBall = 14488;                   // word: the ball record, x at +8 and z at +16
    constexpr uint32_t kBallX = 8, kBallZ = 16;
    constexpr uint32_t kPlayerSlot = 13;                     // s8
    constexpr int32_t kNoPlayer = -2;

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t mode = modeArgument & 0xFF;
    const auto goal_x = [&] {
        return load<float>(match.team(load<uint8_t>(side + kSideTeam)) + kTeamGoalSide) * kHalfLength;
    };

    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        const uint8_t state = load<uint8_t>(side + kSlotStates + slot);
        if (state != kStateChosen && (mode == 0 || state <= 1)) continue;
        if (state == kStateIfFar) {
            // The original also adds a zero to z before squaring it; that changes nothing.
            const float dx = load<float>(side + kSidePointX) - goal_x();
            const float dz = load<float>(side + kSidePointZ);
            const float squared = dx * dx + dz * dz;
            const float distance = kMinDistanceSquared > squared ? 0.0f : std::sqrt(squared);
            if (!(distance > kFarFromGoal)) continue;
        }
        store<uint8_t>(side + kSlotStates + slot, kStateMarked);
        store<uint8_t>(side + kSlotCodes + slot, mode == 1 ? kCodeModeOne : kCodeOther);
    }
    if (mode == 0) return;

    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
    const uint32_t otherTeam = load<uint8_t>(side + kSideOtherTeam);
    const int32_t nearBall =
        call_game<int32_t>(kNearestMember, otherTeam, 1u, load<float>(ball + kBallX), load<float>(ball + kBallZ));
    const uint32_t point = load<uint32_t>(context.address + kContextPoints) + kPointsSecond;
    const int32_t nearPoint = call_game<int32_t>(kNearestExcept, load<uint8_t>(side + kSideOtherTeam), nearBall, 1u,
                                                 load<float>(point), load<float>(point + 4));
    const auto give_code = [&](int32_t number, uint8_t code) {
        if (number == kNoPlayer) return;
        const uint32_t player = match.player(number);
        if (load<uint8_t>(side + kSlotStates + load<int8_t>(player + kPlayerSlot)) != kStateMarked) return;
        store<uint8_t>(side + kSlotCodes + load<int8_t>(player + kPlayerSlot), code);
    };
    give_code(nearBall, kCodeNearestBall);
    give_code(nearPoint, kCodeNearestPoint);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F2418, player_mark_side_slots, game::player::mark_side_slots)
