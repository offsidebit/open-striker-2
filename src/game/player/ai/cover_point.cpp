// Picks one of four positions near the actor's own goal line for an AI record and steers the actor there. Which one
// depends on whether the ball owner's team-mate threatens from a corner and on whether opponents already stand near
// two reference points. The x of every point is the team direction (+76 of the team record) times a distance from
// 50 to 52.25; the z follows the side of the ball. The context (r14) is the match context. The meaning of the four
// choices is not established; they are numbered as the original does.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInCornerZone = 0x0C0A487A;   // player_in_corner_zone(x, z)
constexpr uint32_t kFindNearest =
    0x0C0A27E8;    // team_nearest_outfield_in_half(team, &number, x, z) -> distance of the nearest player
constexpr uint32_t kSteerToPoint = 0x0C0A408E;   // ai_steer_to_point(record, mode, heading, x, z)

// Fields of the match context and the records it points to.
constexpr uint32_t kContextWorld = 4;       // word: world record
constexpr uint32_t kContextState = 8;       // word: match state record; its word +60 is a player index or -2
constexpr uint32_t kContextFocus = 24;      // word: record whose byte +10 is a mode (4 tested)
constexpr uint32_t kContextTeams = 76;      // words: team records
constexpr uint32_t kContextPlayers = 196;   // words: the player records
constexpr uint32_t kStatePlayer = 60;
constexpr uint32_t kFocusMode = 10;
constexpr uint32_t kWorldBall = 14488;      // word: ball record (x +8, z +16)
constexpr uint32_t kWorldTeam = 14516;      // word: a team index compared with the actor's opponents
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kTeamDirection = 76;     // float in a team record

// Fields of the AI record, of player records and of AI records (+0xD00).
constexpr uint32_t kRecordActor = 0;        // word: the actor's player record
constexpr uint32_t kRecordPartner = 4;      // word: second record; its word +132 is the heading passed on
constexpr uint32_t kRecordDone = 14;        // byte, set to 1
constexpr uint32_t kPartnerHeading = 132;
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerTeamIndex = 14;   // s8
constexpr uint32_t kPlayerOpponents = 15;   // s8
constexpr uint32_t kPlayerAi = 3328;        // word: the AI record
constexpr uint32_t kAiAimHeading = 244;     // s16

}  // namespace

// ai_cover_point_step @0C0A158A: choice 2 or 1 when the state's player (+60, a team-mate of the world's team +14516 that the
// actor's opponents match) aims within a quarter turn of his heading and the ball is in a corner zone (2 when the
// ball is within 24.1 of the centre line in z). Otherwise choice 1 when an opponent is within 2.44 of the first
// reference point, 3 when one is within 1.83 of the second, 1 when the ball is within 22.1 of the centre line, else
// 0. Steers with mode 4 and the partner's heading, marks the record done and returns 1 (the value its caller passes
// on).
int32_t ai_cover_point(uint32_t record, ContextPointer context) {
    constexpr int32_t kNoPlayer = -2;
    constexpr uint32_t kQuarterTurn = 0x2000;
    constexpr float kCornerBand = 0x1.819998p+4f;  // game value 24.0999985 (0x41C0CCCC)
    constexpr float kCentreBand = 0x1.619998p+4f;  // game value 22.0999985 (0x41B0CCCC)
    constexpr float kWideBand = 0x1.c19998p+4f;  // game value 28.0999985 (0x41E0CCCC)
    constexpr float kFirstSide = 0x1.3851eap+1f;  // game value 2.43999982 (0x401C28F5)
    constexpr float kSecondSide = 0x1.d47ae0p+0f;  // game value 1.82999992 (0x3FEA3D70)
    constexpr float kFirstDepth = 0x1.907ae0p+5f;  // game value 50.0599976 (0x42483D70)
    constexpr float kSecondDepth = 50.67f;  // 0x424AAE14
    constexpr float kDepth0 = 0x1.999998p+5f;  // game value 51.1999969 (0x424CCCCC)
    constexpr float kDepth1 = 0x1.9f3332p+5f;  // game value 51.8999977 (0x424F9999)
    constexpr float kDepth2 = 52.25f;
    constexpr float kDepth3 = 50.0f;
    constexpr float kSide0Near = 0.5f;
    constexpr float kSide0Far = 0x1.947ae0p+1f;  // game value 3.15999985 (0x404A3D70)
    constexpr float kSide2 = 4.16f;  // 0x40851EB8
    constexpr uint8_t kFocusSpecial = 4;
    constexpr uint32_t kSteerMode = 4;

    // Six saved registers, four saved floats, the return address and four locals: the nearest player's number
    // (+0), the state player's AI record (+4), the partner (+8) and the mirrored side (+12).
    GuestFrame frame(60);
    const uint32_t actor = load<uint32_t>(record + kRecordActor);
    store<uint32_t>(frame[8], load<uint32_t>(record + kRecordPartner));
    const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
    const float direction = load<float>(team + kTeamDirection);
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const auto ball_z = [&]() {
        return load<float>(load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall) + kBallZ);
    };
    const float side = load<float>(load<uint32_t>(world + kWorldBall) + kBallZ) > 0.0f ? 1.0f : -1.0f;
    store<float>(frame[12], -side);

    int32_t choice = 0;
    const uint32_t state_player = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStatePlayer);
    if (static_cast<int32_t>(state_player) != kNoPlayer &&
        load<uint32_t>(world + kWorldTeam) ==
            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(actor + kPlayerOpponents)))) {
        const uint32_t index = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStatePlayer);
        const uint32_t player = load<uint32_t>(context.address + kContextPlayers + 4 * index);
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        store<uint32_t>(frame[4], ai);
        const uint32_t aim = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ai + kAiAimHeading)));
        const int32_t offset = static_cast<int16_t>(aim - load<uint32_t>(player + kPlayerHeading));
        const uint32_t magnitude = static_cast<uint32_t>(offset >= 0 ? offset : -offset) & 0xFFFF;
        if (static_cast<int32_t>(magnitude) < static_cast<int32_t>(kQuarterTurn)) {
            const uint32_t world_now = load<uint32_t>(context.address + kContextWorld);
            const float z = load<float>(load<uint32_t>(world_now + kWorldBall) + kBallZ);
            const float x = load<float>(load<uint32_t>(world_now + kWorldBall) + kBallX);
            if (call_game<int32_t>(kInCornerZone, x, z) != 0) choice = kCornerBand > std::fabs(ball_z()) ? 2 : 1;
        }
    }

    const float first_z = side * kFirstSide;
    const float second_z = load<float>(frame[12]) * kSecondSide;
    if (choice == 0) {
        const auto nearest = [&](float depth, float z) {
            const int32_t opponents = load<int8_t>(actor + kPlayerOpponents);
            return call_game<float>(kFindNearest, static_cast<uint32_t>(opponents), frame[0], direction * depth, z);
        };
        if (kFirstSide > nearest(kFirstDepth, first_z))
            choice = 1;
        else if (kSecondSide > nearest(kSecondDepth, second_z))
            choice = 3;
        if (choice == 0 && kCentreBand > std::fabs(ball_z())) choice = 1;
    }

    float x, z;
    switch (choice) {
        case 0: {
            x = direction * kDepth0;
            float scale;
            if (load<uint8_t>(load<uint32_t>(context.address + kContextFocus) + kFocusMode) == kFocusSpecial)
                scale = kSide0Near;
            else
                scale = kWideBand > std::fabs(ball_z()) ? kSide0Near : kSide0Far;
            z = side * scale;
            break;
        }
        case 1:
            x = direction * kDepth1;
            z = first_z;
            break;
        case 2:
            x = direction * kDepth2;
            z = side * kSide2;
            break;
        default:
            x = direction * kDepth3;
            z = second_z;
            break;
    }
    call_game<void>(kSteerToPoint, record, kSteerMode, load<uint32_t>(load<uint32_t>(frame[8]) + kPartnerHeading), x,
                    z);
    store<uint8_t>(record + kRecordDone, 1);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A158A, ai_cover_point_step, game::player::ai_cover_point)
