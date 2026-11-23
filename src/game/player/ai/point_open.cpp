// Whether the AI point another player picked is usable for `actor`: the point must be close to that player, his
// heading must point into its window, (optionally) the point must lie inside the |x| + |z| <= 52.5 diamond, and no
// member of the actor's team may stand in the cone. The context (r14) is the match context.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kHeadingInWindow = 0x0C09DF94;  // ai_heading_in_target_window(player, x, z) -> s8
constexpr uint32_t kTeamAnyInCone = 0x0C0E4C8A;    // team_any_in_cone(asker, team, heading, band0, band1, offset)
constexpr uint32_t kTimerGate = 0x0C0E3828;        // player_ai_mark_player_on_cycle(player, number, 90, 30)

constexpr uint32_t kContextPlayers = 196;   // match context: words, the player records

// Fields of the record passed in.
constexpr uint32_t kRecordPlayerIndex = 4;  // word: index of the other player
constexpr uint32_t kRecordHeading = 244;    // word: heading handed to team_any_in_cone

// Fields of a player's AI record (the word at player +0xD00).
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;   // the picked point
constexpr uint32_t kAiPointDistance = 592;             // float: distance to the picked point

// Fields of a player record.
constexpr uint32_t kPlayerNumber = 12;      // s8
constexpr uint32_t kPlayerTeamIndex = 14;   // s8

}  // namespace

// ai_target_point_open @0C0A20BC: for the player whose index is the record's word +4: picks his AI point, then runs the
// distance (<= 20.1), window and - unless `skipDiamond` - diamond tests twice in a row, exactly as the original does
// (the second round re-reads the distance and the point; the diamond test reuses the point read first). Then fails
// when team_any_in_cone finds one of the actor's team (bands 0..6, offset 2) along the record's heading (+244).
// On success arms player_ai_mark_player_on_cycle(actor, his number, 90, 30) and returns 1; otherwise returns 0.
int32_t ai_target_point_open(uint32_t actor, uint32_t record, uint8_t skipDiamond, ContextPointer context) {
    constexpr float kMaxDistance = 0x1.419998p+4f;  // game value 20.0999985 (0x41A0CCCC)
    constexpr float kDiamond = 52.5f;
    constexpr float kBandNear = 0.0f, kBandFar = 6.0f;
    constexpr float kConeOffset = 2.0f;  // built as 1 + 1
    constexpr uint32_t kGateTime = 90, kGateStep = 30;

    // Three saved registers, three saved floats, the return address, and two locals: the record (+4) and the flag
    // byte (+0), which the original keeps on the stack.
    GuestFrame frame(36);
    store<uint32_t>(frame[4], record);
    store<uint8_t>(frame[0], skipDiamond);
    const uint32_t other = load<uint32_t>(context.address + kContextPlayers +
                                          4 * load<uint32_t>(load<uint32_t>(frame[4]) + kRecordPlayerIndex));
    const uint32_t ai = Player(other).team();
    call_game<void>(kPickTargetPoint, other);
    const float point_x = load<float>(ai + kAiPointX);
    const float point_z = load<float>(ai + kAiPointZ);

    for (int round = 0; round < 2; ++round) {
        if (load<float>(ai + kAiPointDistance) > kMaxDistance) return 0;
        const int8_t in_window = static_cast<int8_t>(
            call_game<int32_t>(kHeadingInWindow, other, load<float>(ai + kAiPointX), load<float>(ai + kAiPointZ)));
        if (in_window == 0) return 0;
        if (load<int8_t>(frame[0]) == 0) {
            if (std::fabs(point_z) > -std::fabs(point_x) + kDiamond) return 0;
        }
    }

    const uint32_t heading = load<uint32_t>(load<uint32_t>(frame[4]) + kRecordHeading);
    const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
    if (call_game<int32_t>(kTeamAnyInCone, actor, static_cast<uint32_t>(team_index), heading, kBandNear, kBandFar,
                           kConeOffset) != 0)
        return 0;
    const int32_t number = load<int8_t>(other + kPlayerNumber);
    call_game<void>(kTimerGate, actor, static_cast<uint32_t>(number), kGateTime, kGateStep);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A20BC, ai_target_point_open, game::player::ai_target_point_open)
