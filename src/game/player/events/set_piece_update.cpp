// Per-frame update of a set-piece scan record: where the taker should run, how fast and in which mode, followed by
// the refresh of every player's action data for the set piece.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerStorePosXy = 0x0C0F25F8;       // player_store_pos_xy(record, x, z)
constexpr uint32_t kClassifyPoint = 0x0C100564;          // player_classify_point(team, x, z) -> flag bits
constexpr uint32_t kCheckSlotTeam = 0x0C0F5162;          // player_check_slot_team(record, team byte)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;           // rand_float_abs() -> float in 0..1
constexpr uint32_t kDistanceBand = 0x0C1003FC;           // player_distance_band(team, distance) -> 0..3
constexpr uint32_t kSlotCodeIsTwo = 0x0C0B10BE;          // ai_slot_code_is_two(side, x, z)
constexpr uint32_t kSetRampDist = 0x0C0F0AC8;            // player_set_ramp_dist(record)
constexpr uint32_t kUpdateFloatPairs = 0x0C0F518A;       // team_update_player_float_pairs(record)
constexpr uint32_t kChooseTaker = 0x0C0F1790;            // team_choose_set_piece_taker(record)
constexpr uint32_t kPlayerPrepare = 0x0C0F32A8;          // per-player preparation(record, player); XMTRX
constexpr uint32_t kTakerExtras = 0x0C0F3B20;            // set-piece follow-up(record)
constexpr uint32_t kCalcSpeedScale = 0x0C0F0760;         // player_calc_speed_scale(record)
constexpr uint32_t kPairNearestPlayers = 0x0C0F205E;     // player_pair_nearest_players(record)
constexpr uint32_t kClearSpotArea = 0x0C0F1BFC;          // set_piece_clear_spot_area(record)
constexpr uint32_t kFitHeadingWindow = 0x0C0F0B5E;       // team_fit_heading_window(record)

// Fields of the match context (r14).
constexpr uint32_t kContextAngleRoutine = 0;   // word: math_atan2_fixed(fr4, fr5) -> 16-bit angle
constexpr uint32_t kContextWorld = 4;          // word: world block
constexpr uint32_t kContextTeams = 76;         // words: team records
constexpr uint32_t kContextPlayers = 196;      // words: player records
constexpr uint32_t kWorldBall = 14488;         // word: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;

// Fields of the scan record.
constexpr uint32_t kScanTeam = 8;              // u8
constexpr uint32_t kScanMode = 10;             // u8
constexpr uint32_t kScanX = 28, kScanZ = 32;   // floats: the taker's spot
constexpr uint32_t kScanWantedX = 36, kScanWantedZ = 40;   // floats: the requested spot
constexpr uint32_t kScanDistance = 44;         // float: distance to the team's target point
constexpr uint32_t kScanHeading = 60;          // s16
constexpr uint32_t kScanHeadingAlt = 62;       // s16
constexpr uint32_t kScanStyle = 72;            // u8
constexpr uint32_t kScanReset76 = 76;          // word
constexpr uint32_t kScanRunDistance = 84;      // float
constexpr uint32_t kScanRunOffset = 88;        // float
constexpr uint32_t kScanAfterMark = 92;        // float, -2.5
constexpr uint32_t kScanFlag96 = 96;           // u8
constexpr uint32_t kScanSlotTargets = 236;     // 11 words, -2
constexpr uint32_t kScanSlotFlags = 280;       // 11 words, 0
constexpr uint32_t kScanRandomFlag = 336;      // word
constexpr uint32_t kScanLastSlot = 340;        // s8, -2

// Fields of the team record.
constexpr uint32_t kTeamPlayers = 4;           // words: first player index
constexpr uint32_t kTeamLastPlayer = 44;       // word: last player index
constexpr uint32_t kTeamLaneA = 64, kTeamLaneB = 68;     // floats
constexpr uint32_t kTeamLineScale = 72;        // float
constexpr uint32_t kTeamKind = 120;            // word: 1 = the first kind of team
constexpr uint32_t kTeamTargetX = 752, kTeamTargetZ = 756;   // floats

constexpr float kSpotLimitX = 52.0f, kSpotLimitZ = 33.5f;
constexpr float kEdgeX = 0x1.787aep+5f;        // game value 47.059998 (0x423C3D70)
constexpr float kEdgeZ = 0x1.233332p+3f;       // game value 9.099999 (0x41119999)
constexpr float kEdgeSnap = 0x1.807aep+5f;     // game value 48.059998 (0x42403D70)
constexpr float kTinySquared = 0x1.ad7f28p-24f;   // game value 9.9999994e-08 (0x33D6BF94)
constexpr float kLineDepth = 0x1.d47aep+1f;    // game value 3.6599998 (0x406A3D70)
constexpr float kGoalLineX = 52.5f;
constexpr int32_t kQuarterPlus = 16385, kQuarterMinus = -16383;   // added to the corner directions
constexpr uint32_t kNarrowLimit = 9102, kWideLimit = 12743;
constexpr float kFarDistance = 40.0f;
constexpr float kDeepLane = 0x1.24ccccp+3f;    // game value 9.15 (0x41126666)
constexpr float kBallNear = 0x1.3e6664p+4f;    // game value 19.899998 (0x419F3332)
constexpr float kBallFar = 29.0f;
constexpr float kWideX = 26.25f;

}  // namespace

// set_piece_update_actions @0C0F2A88: updates the set-piece scan record `scan` (fields as in player_pair_nearest_players).
// The wanted spot is limited to the pitch (|x| 52, |z| 33.5; a spot in the corner zone beyond |x| 47.06 is moved to
// x = +-48.06), stored, and the distance and heading from the taker's spot to the team's target point are recorded.
// For a team of the first kind the spot is classified against the goal-line corners and the pitch zones and, by
// random choice, a lane and a run are picked (styles 1, 3, 4 and 5); any other team only gets its heading and style 4.
// The slot tables are reset, every player of both teams is prepared twice (around the taker choice) and the follow-up
// routines run; the last of them is tail-called.
void set_piece_update_actions(uint32_t scan, ContextPointer context) {
    {
        SavedCalleeSavedFloats saved_floats;  // the original keeps fr12..fr15 as locals and restores them on return
        GuestFrame frame(48);                 // 6 registers, 4 floats, pr and one local word
        const auto team_record = [&]() {
            const uint32_t index = load<uint8_t>(scan + kScanTeam);
            return load<uint32_t>(context.address + kContextTeams + 4 * index);
        };
        const auto ball_record = [&]() {
            return load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
        };
        const auto rand_float = [&]() { return call_game<float>(kRandFloatAbs); };
        const auto angle_to = [&](float dx, float dz) {
            const uint32_t routine = load<uint32_t>(context.address + kContextAngleRoutine);
            return static_cast<int32_t>(static_cast<int16_t>(call_game<int32_t>(routine, dx, dz)));
        };
        const auto scan_distance = [&]() { return load<float>(scan + kScanDistance); };
        const auto scan_x = [&]() { return load<float>(scan + kScanX); };
        const auto scan_z = [&]() { return load<float>(scan + kScanZ); };
        const auto magnitude16 = [](int32_t value) {
            return static_cast<uint32_t>(value >= 0 ? value : -value) & 0xFFFF;
        };

        // The wanted spot, limited to the pitch. The original has both orderings of the window.
        const auto clamp_window = [](float value, float low, float high) {
            if (low > high) {
                if (high > value) return high;
                return value > low ? low : value;
            }
            if (low > value) return low;
            return value > high ? high : value;
        };
        float spot_x = clamp_window(load<float>(scan + kScanWantedX), -kSpotLimitX, kSpotLimitX);
        float spot_z = clamp_window(load<float>(scan + kScanWantedZ), -kSpotLimitZ, kSpotLimitZ);
        const uint32_t team = team_record();  // r12 for the rest of the function
        store<uint8_t>(scan + kScanMode, 5);
        store<uint32_t>(scan + kScanReset76, 0);
        store<float>(scan + kScanAfterMark, -2.5f);
        store<uint8_t>(scan + kScanFlag96, 0);
        if (std::fabs(spot_x) > kEdgeX && kEdgeZ > std::fabs(spot_z)) {
            spot_x = 0.0f > spot_x ? -kEdgeSnap : kEdgeSnap;
        }
        call_game<void>(kPlayerStorePosXy, scan, spot_x, spot_z);

        // The callee-saved float registers the original uses as locals.
        float fr12 = 0.0f, fr13 = kTinySquared, fr14 = 0.0f, fr15 = 0.0f;
        const float to_target_z = scan_z() - load<float>(team + kTeamTargetZ);
        const float to_target_x = scan_x() - load<float>(team + kTeamTargetX);
        const float squared = to_target_z * to_target_z + to_target_x * to_target_x;
        store<float>(scan + kScanDistance, fr13 > squared ? 0.0f : std::sqrt(squared));
        const int32_t heading = angle_to(load<float>(team + kTeamTargetX) - scan_x(),
                                         load<float>(team + kTeamTargetZ) - scan_z());
        store<uint16_t>(scan + kScanHeadingAlt, static_cast<uint16_t>(heading));
        store<uint16_t>(scan + kScanHeading, static_cast<uint16_t>(heading));

        // The fallback aim (0c0f3042): a random lane for z, the ball decides the x line and the style.
        const auto fallback_aim = [&]() {
            switch (static_cast<int32_t>(op_ftrc(rand_float() * 5.0f))) {
                case 0: fr13 = kDeepLane; break;
                case 1: fr13 = 0x1.24ccccp+2f; break;       // game value 4.575 (0x40926666)
                case 2: fr13 = fr14; break;
                case 3: fr13 = fr15; break;
                case 4: fr13 = -0x1.24ccccp+2f; break;
                default: fr13 = fr12; break;
            }
            bool line_from_team = true;
            if (kBallNear > std::fabs(load<float>(ball_record() + kBallZ))) {
                const uint32_t ball = ball_record();
                if (call_game<uint32_t>(kSlotCodeIsTwo, static_cast<uint32_t>(load<uint8_t>(scan + kScanTeam)),
                                        load<float>(ball + kBallX), load<float>(ball + kBallZ)) != 0) {
                    float depth;
                    switch (static_cast<int32_t>(op_ftrc(rand_float() * 4.0f))) {
                        case 0: depth = 49.75f; break;
                        case 1: depth = 47.0f; break;
                        case 2: depth = 44.25f; break;
                        default: depth = 41.5f; break;
                    }
                    fr15 = load<float>(team + kTeamLineScale) * depth;
                    store<uint8_t>(scan + kScanStyle,
                                   kBallFar > std::fabs(load<float>(ball_record() + kBallZ)) ? 3 : 4);
                    line_from_team = false;
                }
            }
            if (line_from_team) {
                fr15 = load<float>(team + kTeamTargetX);
                store<uint8_t>(scan + kScanStyle, 4);
            }
            if (std::fabs(scan_x()) > kWideX) fr13 = fr13 * 0.25f;
            store<uint16_t>(scan + kScanHeading,
                            static_cast<uint16_t>(angle_to(fr15 - scan_x(), fr13 - scan_z())));
        };

        // Everything below ends in the shared tail (the slot tables and the preparation calls).
        [&]() {
            if (load<uint32_t>(team_record() + kTeamKind) != 1) {
                const float to_x = load<float>(team + kTeamTargetX) - scan_x();
                const float to_z = load<float>(team + kTeamTargetZ) - scan_z();
                store<uint16_t>(scan + kScanHeading, static_cast<uint16_t>(angle_to(to_x, to_z)));
                store<uint8_t>(scan + kScanStyle, 4);
                return;
            }
            fr14 = kLineDepth;
            fr15 = -kLineDepth;
            // The directions from the spot to the two goal-line points, each turned by a quarter.
            int32_t first, second, turn;
            if (load<uint8_t>(scan + kScanTeam) == 1) {
                fr12 = -kGoalLineX;
                first = angle_to(-scan_x() + fr12, -scan_z() + fr14);
                first = static_cast<int16_t>(first + kQuarterPlus);
                second = angle_to(-scan_x() + fr12, -scan_z() + fr15);
                turn = kQuarterPlus;
            } else {
                fr12 = kGoalLineX;
                first = angle_to(-scan_x() + fr12, -scan_z() + fr15);
                first = static_cast<int16_t>(first + kQuarterMinus);
                second = angle_to(-scan_x() + fr12, -scan_z() + fr14);
                turn = kQuarterMinus;
            }
            const int32_t summed = static_cast<int16_t>(second + turn);
            uint32_t narrow = 1;
            if (magnitude16(summed) > kNarrowLimit && magnitude16(first) > kNarrowLimit) narrow = 0;
            uint32_t wide = 1;
            if (magnitude16(summed) > kWideLimit && magnitude16(first) > kWideLimit) wide = 0;
            store<uint32_t>(frame[0], wide);
            const uint32_t zones = call_game<uint32_t>(kClassifyPoint, team, scan_x(), scan_z());
            if ((zones & 0x12) != 0) {
                store<uint32_t>(frame[0], 0);
                narrow = 0;
            }
            fr12 = -kDeepLane;

            if (scan_distance() > kFarDistance) {
                fallback_aim();
                return;
            }
            if (narrow == 1) {
                const int32_t slot_team = load<int8_t>(scan + kScanTeam);
                if (call_game<uint32_t>(kCheckSlotTeam, scan, static_cast<uint32_t>(slot_team)) != 0 &&
                    0.5f > rand_float()) {
                    switch (static_cast<int32_t>(op_ftrc(rand_float() * 6.0f))) {
                        case 0: fr15 = kDeepLane; break;
                        case 1: fr15 = 0x1.191684p+2f; break;     // game value 4.3919992 (0x408C8B42)
                        case 2: fr15 = 0x1.47ef9cp+1f; break;     // game value 2.5619998 (0x4023F7CE)
                        case 3: fr15 = -0x1.47ef9cp+1f; break;
                        case 4: fr15 = -0x1.191684p+2f; break;
                        default: fr15 = fr12; break;
                    }
                    store<uint16_t>(scan + kScanHeading, static_cast<uint16_t>(angle_to(
                                        load<float>(team + kTeamTargetX) - scan_x(), fr15 - scan_z())));
                    store<uint8_t>(scan + kScanStyle, 1);
                    return;
                }
            }
            if (scan_distance() > kFarDistance || load<uint32_t>(frame[0]) != 1) {
                fallback_aim();
                return;
            }
            // Near enough and inside the wide window: a run from the lane values of the team, by the distance band.
            bool run = false;
            if (call_game<uint32_t>(kDistanceBand, team, scan_x()) == 0 && 0x1.999998p-1f > rand_float()) run = true;
            if (!run && call_game<uint32_t>(kDistanceBand, team, scan_x()) != 1) {
                fallback_aim();
                return;
            }
            fr12 = 0x1.3851eap+1f;   // game value 2.4399998 (0x401C28F5)
            fr14 = 0x1.a8ac5ap+1f;   // game value 3.3177598 (0x4054562D)
            switch (static_cast<int32_t>(op_ftrc(rand_float() * 9.0f))) {
                case 0: fr15 = load<float>(team + kTeamLaneA) * 0x1.3e8142p+2f; break;   // 4.9766393 (0x409F40A1)
                case 1: fr15 = load<float>(team + kTeamLaneA) * fr14; break;
                case 2: fr15 = load<float>(team + kTeamLaneA) * 0x1.d47adep+1f; break;   // 3.6599996 (0x406A3D6F)
                case 3: fr15 = load<float>(team + kTeamLaneA) * fr12; break;
                case 4: fr15 = 0.0f; break;
                case 5: fr15 = load<float>(team + kTeamLaneB) * fr12; break;
                case 6: fr15 = load<float>(team + kTeamLaneB) * 0x1.d47adep+1f; break;
                case 7: fr15 = load<float>(team + kTeamLaneB) * fr14; break;
                default: fr15 = load<float>(team + kTeamLaneB) * 0x1.3e8142p+2f; break;
            }
            store<uint16_t>(scan + kScanHeading, static_cast<uint16_t>(angle_to(
                                load<float>(team + kTeamTargetX) - scan_x(), fr15 - scan_z())));
            const float run_z = scan_z() - fr15;
            const float run_x = scan_x() - load<float>(team + kTeamTargetX);
            const float run_squared = run_z * run_z + run_x * run_x;
            store<float>(scan + kScanDistance, fr13 > run_squared ? 0.0f : std::sqrt(run_squared));
            store<uint8_t>(scan + kScanStyle, 5);
            fr13 = 10.0f;
            fr15 = 20.0f;
            float random_part;
            float slope;
            if (!(scan_distance() > 35.0f) && 0x1.666666p-1f > rand_float()) {
                store<uint8_t>(scan + kScanFlag96, 1);
                random_part = rand_float() * fr15;
                slope = 1.5f;
            } else {
                random_part = rand_float() * fr15;
                slope = 1.0f + 1.0f;
            }
            store<float>(scan + kScanRunDistance, slope * scan_distance() + random_part + fr13);
            if (load<float>(scan + kScanRunDistance) > 100.0f) store<float>(scan + kScanRunDistance, 100.0f);
            store<uint32_t>(scan + kScanRandomFlag, 0x1.999998p-2f > rand_float() ? 0 : 1);
            float offset;
            switch (static_cast<int32_t>(op_ftrc(rand_float() * 9.0f))) {
                case 0: case 1: case 2: offset = load<float>(team + kTeamLaneA) * fr14; break;
                case 3: offset = load<float>(team + kTeamLaneA) * fr12; break;
                case 4: offset = 0.0f; break;
                case 5: offset = load<float>(team + kTeamLaneB) * fr12; break;
                default: offset = load<float>(team + kTeamLaneB) * fr14; break;
            }
            store<float>(scan + kScanRunOffset, offset);
        }();

        // Slot tables and the preparation of every player of both teams.
        call_game<void>(kSetRampDist, scan);
        for (uint32_t offset = 0; offset < 4 * 11; offset += 4) {
            store<uint32_t>(scan + kScanSlotTargets + offset, static_cast<uint32_t>(-2));
            store<uint32_t>(scan + kScanSlotFlags + offset, 0);
        }
        store<uint8_t>(scan + kScanLastSlot, static_cast<uint8_t>(-2));
        const auto prepare_teams = [&]() {
            for (uint32_t offset = 0; offset < 8; offset += 4) {
                const uint32_t record = load<uint32_t>(context.address + kContextTeams + offset);
                int32_t index = static_cast<int32_t>(load<uint32_t>(record + kTeamPlayers));
                while (index <= static_cast<int32_t>(load<uint32_t>(record + kTeamLastPlayer))) {
                    const uint32_t player =
                        load<uint32_t>(context.address + kContextPlayers + 4 * static_cast<uint32_t>(index));
                    call_game<void>(kPlayerPrepare, scan, player);
                    ++index;
                }
            }
        };
        prepare_teams();
        call_game<void>(kUpdateFloatPairs, scan);
        call_game<void>(kChooseTaker, scan);
        call_game<void>(kTakerExtras, scan);
        prepare_teams();
        call_game<void>(kCalcSpeedScale, scan);
        call_game<void>(kPairNearestPlayers, scan);
        call_game<void>(kClearSpotArea, scan);
        call_game<void>(kFitHeadingWindow, scan);
    }
    tail_call_game<void>(kUpdateFloatPairs, scan);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F2A88, set_piece_update_actions, game::player::set_piece_update_actions)
