// The owner value of a player: a distance (at least 2) the AI uses for the player when it is in charge. It starts
// from a reference point and a reach chosen by the situation; the point is kept inside the pitch (|x| <= 52.5,
// |z| <= 34), and when the team has a defended line (its +872 is set) the reach is cut where the ray from the point
// along the player's heading crosses that line.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kKindFlagTest = 0x0C10A056;     // player_kind_flag_test(kind, mask) -> non-zero when set
constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;  // player_check_match_owner() -> 1 in the owning match states
constexpr uint32_t kFreeLane = 0x0C0E33BE;         // ai_point_is_free_lane(player, mode) -> 1 when the lane is free
constexpr uint32_t kProbeCell = 0x0C100360;        // player_probe_cell(team, mode, x, z) -> 4 on a hit
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, out a, out b, a, b, radius)
constexpr uint32_t kSegmentHit = 0x0C109D98;       // math_segment_intersection(out x, out z, 8 floats) -> 1 on a hit

// Fields of the player.
constexpr uint32_t kPlayerSlot = 12;       // s8
constexpr uint32_t kPlayerTeam = 14;       // s8: index into MatchContext::team
constexpr uint32_t kPlayerOtherTeam = 15;  // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;    // pointer: the AI state record

// Fields of the AI state record.
constexpr uint32_t kStateTeam = 13;          // s8: index into MatchContext::team
constexpr uint32_t kStateReachBase = 156;    // float
constexpr uint32_t kStateHalfSpread = 176;   // s8
constexpr uint32_t kStateKind = 177;         // s8
constexpr uint32_t kStateKindOther = 178;    // s8
constexpr uint32_t kStateHeading = 244;      // word: heading (16-bit angle)
constexpr uint32_t kStatePoint = 524;        // x, z floats
constexpr uint32_t kStateTargetPoint = 576;  // x, z floats, written by the target-point pick
constexpr uint32_t kStateTargetReach = 592;  // float

// Fields of a team record.
constexpr uint32_t kTeamLineOffset = 76;     // float, scaled by 6
constexpr uint32_t kTeamSideCodeLeft = 60;   // s8 codes; 3 is special
constexpr uint32_t kTeamSideCodeRight = 61;
constexpr uint32_t kTeamFlag192 = 192;       // s8
constexpr uint32_t kTeamMarked = 852;        // word: a player index
constexpr uint32_t kTeamLine = 872;          // word: -2 when the team has no defended line
constexpr uint32_t kTeamLineX = 880;         // float

// Fields of other records.
constexpr uint32_t kModeFlag = 10;           // s8 of the mode record (context +0x18)
constexpr uint32_t kMatchStatePlayer = 80;   // word: a player index
constexpr uint32_t kMatchStateFlag216 = 216;  // word

constexpr uint32_t kNoLine = 0xFFFFFFFEu;
constexpr int8_t kSpecialSideCode = 3;
constexpr int8_t kSpecialKind = 3;
constexpr int32_t kProbeHit = 4;

constexpr float kMinimum = 2.0f;
constexpr float kReachDivisor = 3.0f;
constexpr float kFarReach = 6.0f;
constexpr float kLineScale = 6.0f;
constexpr float kHalfLength = 52.5f;
constexpr float kHalfWidth = 34.0f;
constexpr float kMinSquaredDistance = 0x1.ad7f28p-24f;  // 1e-7 (0x33D6BF94)

// `value` limited to [low, high], tested the way the game's clamp does it (it also handles reversed bounds).
float clamp(float value, float low, float high) {
    if (low > high) {
        if (high > value) return high;
        return value > low ? low : value;
    }
    if (low > value) return low;
    return value > high ? high : value;
}

float distance(float dx, float dz) {
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    return kMinSquaredDistance > squared ? 0.0f : std::sqrt(squared);
}

bool kind_flag(int8_t kind, uint32_t mask) {
    return call_game<int32_t>(kKindFlagTest, static_cast<uint32_t>(static_cast<int32_t>(kind)), mask) != 0;
}

int32_t match_owner() { return call_game<int32_t>(kCheckMatchOwner); }

int32_t free_lane(const MatchContext& match) {
    constexpr uint32_t kLaneMode = 3;
    return call_game<int32_t>(kFreeLane, match.player(load<int32_t>(match.state() + kMatchStatePlayer)), kLaneMode);
}

}  // namespace

// player_owner_value(player) -> float: see the top of the file.
float owner_value(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 60;  // four registers, fr12..fr15, pr and six words of locals
    const GuestFrame frame(kFrameBytes);
    constexpr uint32_t kLocalZ = 0, kLocalX = 4, kLocalHalfWidth = 8, kLocalEndX = 12, kLocalEndZ = 16;
    const MatchContext match(context);

    const uint32_t state = load<uint32_t>(player + kPlayerState);
    const uint32_t team = match.team(load<int8_t>(state + kStateTeam));
    const uint32_t otherTeam = match.team(load<int8_t>(player + kPlayerOtherTeam));
    const bool pointAhead = load<float>(state + kStatePoint) > load<float>(player + kPlayerX);
    const bool specialSide =
        load<int8_t>(otherTeam + (pointAhead ? kTeamSideCodeLeft : kTeamSideCodeRight)) == kSpecialSideCode;

    float x = 0.0f, z = 0.0f, reach = 0.0f;
    const auto at_player = [&]() {
        x = load<float>(player + kPlayerX);
        z = load<float>(player + kPlayerZ);
    };
    const auto at_state_point = [&]() {
        x = load<float>(state + kStatePoint);
        z = load<float>(state + kStatePoint + 4);
    };

    if (load<int8_t>(load<uint32_t>(context.address + 24) + kModeFlag) != 0) {
        // The state's point, with a reach growing with its distance and its kind and spread bytes.
        const float kind = static_cast<float>(load<int8_t>(state + kStateKind));
        const float halfSpread = static_cast<float>(load<int8_t>(state + kStateHalfSpread)) / kMinimum;
        at_state_point();
        const float base = kind + halfSpread;
        reach = distance(load<float>(player + kPlayerX) - x, load<float>(player + kPlayerZ) - z) / kReachDivisor + base;
        reach = reach + kMinimum;
    } else if (load<int8_t>(match.team(load<int8_t>(player + kPlayerTeam)) + kTeamFlag192) != 0) {
        at_player();
        reach = kFarReach;
        if (kind_flag(load<int8_t>(state + kStateKind), 3)) {
            if (match_owner() == 0) {
                reach = kMinimum;
            } else {
                const uint32_t markedIndex =
                    load<uint32_t>(match.team(load<int8_t>(player + kPlayerOtherTeam)) + kTeamMarked);
                const uint32_t marked = load<uint32_t>(match.player(static_cast<int32_t>(markedIndex)) + kPlayerState);
                if (kind_flag(load<int8_t>(marked + kStateKindOther), 12) || free_lane(match) == 1) reach = kMinimum;
            }
        }
    } else if (load<uint32_t>(match.state() + kMatchStatePlayer) ==
               static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)))) {
        // The player the match state names: its picked target point, unless it is in an awkward spot.
        bool pick = true;
        constexpr uint32_t kProbeMode = 2;
        const bool hit = call_game<int32_t>(kProbeCell, team, kProbeMode, load<float>(player + kPlayerX),
                                            load<float>(player + kPlayerZ)) == kProbeHit;
        if ((hit || load<int8_t>(state + kStateKind) != kSpecialKind) && specialSide && match_owner() == 0) {
            pick = false;
        }
        if (pick) {
            call_game<void>(kPickTargetPoint, player);
            x = load<float>(state + kStateTargetPoint);
            z = load<float>(state + kStateTargetPoint + 4);
            reach = load<float>(state + kStateTargetReach) / kReachDivisor;
        } else {
            at_player();
            reach = kMinimum;
        }
    } else if (load<uint32_t>(match.state() + kMatchStateFlag216) == 0 && free_lane(match) == 1) {
        at_player();
        reach = specialSide ? kMinimum : load<float>(state + kStateReachBase) / kReachDivisor;
    } else if (specialSide) {
        at_player();
        reach = kMinimum;
    } else {
        at_state_point();
        reach = distance(load<float>(player + kPlayerX) - x, load<float>(player + kPlayerZ) - z) / kReachDivisor;
        if (match_owner() == 1) {
            const float limit = load<float>(state + kStateReachBase) / kReachDivisor;
            if (reach > limit) reach = limit;
        }
    }

    x = clamp(x, -kHalfLength, kHalfLength);
    store<float>(frame[kLocalX], x);
    store<float>(frame[kLocalHalfWidth], kHalfWidth);
    z = clamp(z, -kHalfWidth, kHalfWidth);
    store<float>(frame[kLocalZ], z);

    call_game<void>(kPolarOffset, load<uint32_t>(state + kStateHeading), frame[kLocalEndX], frame[kLocalEndZ], x, z,
                    reach);
    if (load<uint32_t>(team + kTeamLine) != kNoLine) {
        const float lineX = clamp(kLineScale * load<float>(team + kTeamLineOffset) + load<float>(team + kTeamLineX),
                                  -kHalfLength, kHalfLength);
        const int32_t hit = call_game<int32_t>(kSegmentHit, frame[kLocalEndX], frame[kLocalEndZ], x, z,
                                               load<float>(frame[kLocalEndX]), load<float>(frame[kLocalEndZ]), lineX,
                                               kHalfWidth, lineX, -kHalfWidth);
        if (hit == 1) {
            reach = distance(x - load<float>(frame[kLocalEndX]), z - load<float>(frame[kLocalEndZ]));
        }
    }
    if (kMinimum > reach) reach = kMinimum;
    return reach;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E45E4, player_owner_value, game::player::owner_value)
