// The runners into the target window: the two team members nearest to the window's ends (team_target_window) are
// sent towards them, or, when they are markers, towards the lead point of their attacker.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;    // player_ai_pick_target_point(player): fills the AI's +0x240
constexpr uint32_t kTargetWindow = 0x0C103EA4;       // team_target_window(unused, team, &x0, &z0, x, z; &x1, &z1)
constexpr uint32_t kNearestExcluding = 0x0C0E1C2E;   // team_nearest_member_excluding(team, a, b, c, x, z; d, offset)
constexpr uint32_t kReceiverLeadPoint = 0x0C0CA3CE;  // player_receiver_lead_point(passer, receiver, &x, &z)
constexpr uint32_t kProjectOnLine = 0x0C109E36;      // math_project_point_on_line(&x, &z, p, a, b)
constexpr uint32_t kQueueRunEvent = 0x0C102AB6;      // player_event_queue_push_rev(player, code, x, z)
constexpr uint32_t kSegmentIntersection = 0x0C109D98;  // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0
constexpr uint32_t kPairCheckA = 0x0C0E3968;         // player_pair_check_polar_and_intersection(player, other) -> byte
constexpr uint32_t kPairCheckB = 0x0C0E3D12;         // player_pair_check_lerp_and_intersection(player, other) -> byte
constexpr uint32_t kQueueStateEvent = 0x0C1040BA;    // player_queue_state_event(player, mode)

}  // namespace

// Sends team `teamIndex`'s runners into its target window (`unused` is handed on to team_target_window, which ignores
// it). Only in restarts (match state codes 8 and 9), with the state's +0xD8 set, or in state 5 when the team holds its
// line beyond 41.5. Returns 1 when it queued the runs, else 0.
//
// The ball owner's target point is the reference of the window. The candidates are the members nearest to each end
// (team_nearest_member_excluding, skipping up to three members whose AI byte +0x78 is set); when both ends find the
// same player, the end farther from it looks again without it. Outside state 9 each runner that is one of the team's
// markers (+0x284) only works out the lead point to its attacker (+0x28C); any other is sent to its end with run
// event 1 - in state 8, when the window is not free, to the end projected onto the line from the end to the owner's
// target point. In state 9 with a free window and a set kick point (world +0x396C), the runner nearer the kick's side
// may instead cut to where the kick's line crosses its end's x (within 3.785 of the centre) when it is beyond the
// world record's x and the line zone; every runner not sent there gets the two pair checks against the owner (AI
// +0x7A/+0x7B) and a state event.
int32_t team_send_window_runners(uint32_t unused, uint32_t teamIndex, ContextPointer context) {
    // Team record.
    constexpr uint32_t kTeamModeBeyond = 0x3C, kTeamModeWithin = 0x3D;  // s8, chosen by an x comparison
    constexpr uint32_t kTeamFirstMember = 0x08, kTeamLastMember = 0x2C;  // words: member indices
    constexpr uint32_t kTeamMarkers = 0x284, kTeamAttackers = 0x28C;    // two words each: player numbers
    constexpr uint32_t kTeamHeldLineX = 0x36C;  // float
    // Player and AI records.
    constexpr uint32_t kPlayerNumber = 0x0C;    // s8
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiBusy = 0x78;          // s8: non-zero keeps the member out of the search
    constexpr uint32_t kAiPairA = 0x7A, kAiPairB = 0x7B;  // bytes: results of the pair checks
    constexpr uint32_t kAiTargetX = 0x240, kAiTargetZ = 0x244;
    // Match state and world.
    constexpr uint32_t kStateCode = 0x04, kStateOwner = 0x50, kStateForce = 0xD8;
    constexpr uint32_t kWorldKickRecord = 0x3898;  // pointer: record with a point at +8/+0x10
    constexpr uint32_t kWorldBallFlag = 0x3958;  // s8
    constexpr uint32_t kWorldKickTaker = 0x396C;  // word: -2 for none
    constexpr uint32_t kWorldKickX = 0x3980, kWorldKickZ = 0x3988;
    constexpr uint32_t kKickPointX = 0x08, kKickPointZ = 0x10;

    constexpr int32_t kNone = -2;
    constexpr uint32_t kStateHeldLine = 5, kStateRestart = 8, kStateCornerRestart = 9;
    constexpr int8_t kModeLine = 3;
    constexpr int32_t kRunCode = 1;
    constexpr int32_t kExcludedMax = 3;
    constexpr float kLineZoneX = 41.5f;
    const float kCutHalfWidth = 0x1.e47ae0p+1f;  // 3.785 (0x40723D70)
    // The original's stack frame: lead point, kick cut, window ends (z then x, two each), and the two runners.
    constexpr uint32_t kLeadX = 12, kLeadZ = 16, kCutX = 32, kCutZ = 36;
    constexpr uint32_t kWindowZ = 64, kWindowX = 72, kRunners = 104;
    constexpr uint32_t kFrameBytes = 156;  // r8-r13, fr12-fr15, pr and 112 bytes of locals

    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const auto window_x = [&](uint32_t end) { return frame[kWindowX + 4 * end]; };
    const auto window_z = [&](uint32_t end) { return frame[kWindowZ + 4 * end]; };
    const uint32_t team = ctx.team(static_cast<uint8_t>(teamIndex));
    const auto mode = [&](bool beyond) { return load<int8_t>(team + (beyond ? kTeamModeBeyond : kTeamModeWithin)); };
    int32_t queued = 0;

    const uint32_t state = ctx.state();
    if (load<int32_t>(state + kStateForce) != 1 && load<uint32_t>(state + kStateCode) != kStateRestart &&
        load<uint32_t>(state + kStateCode) != kStateCornerRestart) {
        if (load<uint32_t>(state + kStateCode) != kStateHeldLine) return queued;
        if (mode(load<float>(team + kTeamHeldLineX) > kLineZoneX) != kModeLine) return queued;
    }

    const uint32_t owner = ctx.player(load<int32_t>(ctx.state() + kStateOwner));
    const uint32_t ownerAi = load<uint32_t>(owner + kPlayerAi);
    call_game<void>(kPickTargetPoint, owner);
    const float ownerTargetX = load<float>(ownerAi + kAiTargetX);
    const float ownerTargetZ = load<float>(ownerAi + kAiTargetZ);
    int8_t windowFree;
    {
        const PushedWords secondEnd{window_z(1), window_x(1)};
        windowFree = static_cast<int8_t>(call_game<int32_t>(kTargetWindow, unused,
                                                            static_cast<int32_t>(static_cast<int8_t>(teamIndex)),
                                                            window_x(0), window_z(0), ownerTargetX, ownerTargetZ));
    }

    int32_t excluded[4] = {kNone, kNone, kNone, kNone};
    int32_t excludedCount = 0;
    for (int32_t index = load<int32_t>(team + kTeamFirstMember);
         !(index > load<int32_t>(team + kTeamLastMember)) && excludedCount < kExcludedMax; ++index) {
        const uint32_t ai = load<uint32_t>(ctx.player(index) + kPlayerAi);
        if (load<int8_t>(ai + kAiBusy) != 0) excluded[excludedCount++] = index;
    }

    const uint32_t side = static_cast<uint8_t>(teamIndex);
    const auto nearest_to_end = [&](uint32_t end) {
        const uint32_t slot = frame[kRunners + 4 * end];
        const PushedWords pushed{slot, 1, static_cast<uint32_t>(excluded[3])};
        const int32_t number = call_game<int32_t>(kNearestExcluding, side, excluded[0], excluded[1], excluded[2],
                                                  load<float>(window_x(end)), load<float>(window_z(end)));
        store<uint32_t>(slot, ctx.player(number));
    };
    const auto runner = [&](uint32_t end) { return load<uint32_t>(frame[kRunners + 4 * end]); };
    nearest_to_end(0);
    nearest_to_end(1);
    if (runner(0) == runner(1)) {
        const uint32_t both = runner(0);
        const float toFirst = planar_distance(load<float>(both + kPlayerX) - load<float>(window_x(0)),
                                              load<float>(both + kPlayerZ) - load<float>(window_z(0)));
        const float toSecond = planar_distance(load<float>(both + kPlayerX) - load<float>(window_x(1)),
                                               load<float>(both + kPlayerZ) - load<float>(window_z(1)));
        const uint32_t farther = toFirst > toSecond ? 0 : 1;
        excluded[3] = load<int8_t>(runner(0) + kPlayerNumber);
        nearest_to_end(farther);
    }

    const auto number_of = [&](uint32_t end) {
        return static_cast<int32_t>(load<int8_t>(runner(end) + kPlayerNumber));
    };
    const auto queue_run = [&](uint32_t end, float x, float z) {
        call_game<void>(kQueueRunEvent, number_of(end), kRunCode, x, z);
    };

    if (load<uint32_t>(ctx.state() + kStateCode) != kStateCornerRestart) {
        const bool windowBlocked = windowFree == 0;
        for (uint32_t end = 0; end < 2; ++end) {
            int32_t marker = kNone;
            uint32_t pairIndex = 0;
            for (; pairIndex < 2; ++pairIndex) {
                if (load<int32_t>(team + kTeamMarkers + 4 * pairIndex) == number_of(end)) {
                    marker = number_of(end);
                    break;
                }
            }
            if (marker != kNone) {
                // A marker stays with its attacker; the original then measures the runner's distances to its end and
                // to the lead point but goes on the same way whichever is smaller.
                call_game<void>(kReceiverLeadPoint, number_of(end),
                                load<int32_t>(team + kTeamAttackers + 4 * pairIndex), frame[kLeadX], frame[kLeadZ]);
                continue;
            }
            if (windowBlocked && load<uint32_t>(ctx.state() + kStateCode) == kStateRestart) {
                const uint32_t who = runner(end);
                call_game<void>(kProjectOnLine, window_x(end), window_z(end), load<float>(who + kPlayerX),
                                load<float>(who + kPlayerZ), ownerTargetX, ownerTargetZ, load<float>(window_x(end)),
                                load<float>(window_z(end)));
            }
            queue_run(end, load<float>(window_x(end)), load<float>(window_z(end)));
            queued = 1;
        }
        return queued;
    }

    const auto check_pairs = [&](uint32_t end) {
        const uint32_t runnerAi = load<uint32_t>(runner(end) + kPlayerAi);
        {
            const PushedWords result{runnerAi + kAiPairA};
            store<uint8_t>(runnerAi + kAiPairA,
                           static_cast<uint8_t>(call_game<int32_t>(kPairCheckA, runner(end), owner)));
        }
        {
            const PushedWords result{runnerAi + kAiPairB};
            store<uint8_t>(runnerAi + kAiPairB,
                           static_cast<uint8_t>(call_game<int32_t>(kPairCheckB, runner(end), owner)));
        }
        call_game<void>(kQueueStateEvent, number_of(end),
                        static_cast<int32_t>(load<int8_t>(ctx.world() + kWorldBallFlag)));
    };

    if (windowFree == 1 && load<int32_t>(ctx.world() + kWorldKickTaker) != kNone) {
        const uint32_t world = ctx.world();
        const float kickZ = load<float>(world + kWorldKickZ);
        const bool firstNearer = (0.0f > kickZ && load<float>(window_z(1)) > load<float>(window_z(0))) ||
                                 (kickZ > 0.0f && load<float>(window_z(0)) > load<float>(window_z(1)));
        const uint32_t nearEnd = firstNearer ? 0 : 1;
        const uint32_t farEnd = firstNearer ? 1 : 0;
        const float runnerX = load<float>(runner(nearEnd) + kPlayerX);
        const uint32_t kick = load<uint32_t>(world + kWorldKickRecord);
        const float kickPointX = load<float>(kick + kKickPointX);
        bool cut = false;
        if (mode(runnerX > kickPointX) == kModeLine && mode(runnerX > kLineZoneX) == kModeLine) {
            const float endX = load<float>(window_x(nearEnd));
            const int32_t crosses =
                call_game<int32_t>(kSegmentIntersection, frame[kCutX], frame[kCutZ], kickPointX,
                                   load<float>(kick + kKickPointZ), load<float>(world + kWorldKickX),
                                   load<float>(world + kWorldKickZ), endX, kCutHalfWidth, endX, -kCutHalfWidth);
            if (crosses == 1) {
                queue_run(nearEnd, load<float>(frame[kCutX]), load<float>(frame[kCutZ]));
                cut = true;
            }
        }
        if (!cut) check_pairs(nearEnd);
        check_pairs(farEnd);
        return 1;
    }

    for (uint32_t end = 0; end < 2; ++end) {
        if (windowFree == 1) {
            const uint32_t kick = load<uint32_t>(ctx.world() + kWorldKickRecord);
            if (mode(load<float>(runner(end) + kPlayerX) > load<float>(kick + kKickPointX)) == kModeLine &&
                mode(load<float>(runner(end) + kPlayerX) > kLineZoneX) == kModeLine) {
                queue_run(end, load<float>(window_x(end)), load<float>(window_z(end)));
                continue;
            }
        }
        check_pairs(end);
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C103704, team_send_window_runners, game::player::team_send_window_runners)
