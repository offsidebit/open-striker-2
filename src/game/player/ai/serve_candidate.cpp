// ai_polar_candidate_scan (called only by ai_serve_request): the point a player serves toward, by the team modes of
// the ball holder's and the ball's positions.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {

// Writes the serve point of `player` to `*x`, `*z` and returns 1, or returns 0 without a point. With the own team's
// mode (+60 beyond the line team +72 x 26.25, else +61) at 2 for the holder's x (the player of state +80) or the
// world value +14692: the point 1 unit from the other team's player +820 in the AI record's direction +132. With
// mode 3 for the line +76 x 26.25: the point at x = team +76 x 51.875 and z = the team's float +64 + 4 * (byte +58
// when the player's z is positive, else +59) times 3.285 plus half the cosine of the angle toward the ball from
// there (the world value +14696, clamped to +-3.285, as the ball's z). Otherwise, when the holder is on another
// team and the own team's mode for the holder's x is 3: 1 unit from the one of the other team's players +824,
// +828, +832 that the AI value +252 ranks (the first when both others are above it, else the second when the third
// is above it, else the third).
int32_t polar_candidate_scan(uint32_t player, uint32_t x, uint32_t z, ContextPointer context) {
    constexpr uint32_t kPolarOffset = 0x0C0E4EF8;   // math_polar_offset16(angle, &x, &z, x, z, radius)
    constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxTeams = 76, kCtxPlayers = 196;
    constexpr uint32_t kStateHolder = 80, kWorldValueA = 14692, kWorldValueB = 14696, kWorldBall = 14488;
    constexpr uint32_t kBallX = 8, kPlayerTeam = 14, kPlayerOtherTeam = 15, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kPlayerAi = 3328, kAiDirection = 132, kAiRank = 252;
    constexpr uint32_t kTeamLine = 72, kTeamLine3 = 76, kTeamModeBeyond = 60, kTeamModeWithin = 61;
    constexpr uint32_t kTeamRowPositive = 58, kTeamRowOther = 59, kTeamRows = 64;
    constexpr uint32_t kOtherMode2 = 820, kOtherFirst = 824, kOtherSecond = 828, kOtherThird = 832;
    constexpr float kLineScale = 26.25f, kPointScale = 51.875f, kHalf = 0.5f;
    const float kEdge = 0x1.a47ae0p+1f;   // 3.285 (0x40523D70)
    // Locals: z at +0, x at +4, the AI record (later the angle) at +8, cosine +12, sine +16, the two out pointers.
    constexpr uint32_t kLocalZ = 0, kLocalX = 4, kLocalAi = 8, kLocalCos = 12, kLocalSin = 16;
    constexpr uint32_t kLocalOutZ = 20, kLocalOutX = 24;
    const GuestFrame frame(40);   // r13, fr15, pr and 28 bytes of locals
    store<uint32_t>(frame[kLocalOutX], x);
    store<uint32_t>(frame[kLocalOutZ], z);
    store<uint32_t>(frame[kLocalAi], load<uint32_t>(player + kPlayerAi));
    const auto teamAt = [&](uint32_t indexField) {
        return load<uint32_t>(context.address + kCtxTeams +
                              4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + indexField))));
    };
    const uint32_t team = teamAt(kPlayerTeam), other = teamAt(kPlayerOtherTeam);
    const auto playerAt = [&](uint32_t number) { return load<uint32_t>(context.address + kCtxPlayers + 4 * number); };
    const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
    const uint32_t holder = playerAt(load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateHolder));
    const float holderX = load<float>(holder + kPlayerX);
    const float worldValue = load<float>(world + kWorldValueA);
    store<float>(frame[kLocalX], 0.0f);
    store<float>(frame[kLocalZ], 0.0f);
    const auto modeAt = [&](float position, float line) {
        return load<int8_t>(team + (position > line ? kTeamModeBeyond : kTeamModeWithin));
    };
    // The point one unit from `target` in the AI record's direction.
    const auto offsetFrom = [&](uint32_t target) {
        const uint32_t direction = load<uint32_t>(load<uint32_t>(frame[kLocalAi]) + kAiDirection);
        call_game(kPolarOffset, direction, frame[kLocalX], frame[kLocalZ], load<float>(target + kPlayerX),
                  load<float>(target + kPlayerZ), 1.0f);
    };
    const auto finish = [&] {
        store<float>(load<uint32_t>(frame[kLocalOutX]), load<float>(frame[kLocalX]));
        store<float>(load<uint32_t>(frame[kLocalOutZ]), load<float>(frame[kLocalZ]));
        return 1;
    };

    const float line = load<float>(team + kTeamLine) * kLineScale;
    if (modeAt(holderX, line) == 2 || modeAt(worldValue, line) == 2) {
        offsetFrom(playerAt(load<uint32_t>(other + kOtherMode2)));
        return finish();
    }
    const float line3 = load<float>(team + kTeamLine3) * kLineScale;
    if (modeAt(holderX, line3) == 3 || modeAt(worldValue, line3) == 3) {
        const int8_t row = load<int8_t>(team + (load<float>(player + kPlayerZ) > 0.0f ? kTeamRowPositive : kTeamRowOther));
        float ballZ;
        if (-kEdge > load<float>(world + kWorldValueB))
            ballZ = -kEdge;
        else if (load<float>(world + kWorldValueB) > kEdge)
            ballZ = kEdge;
        else
            ballZ = load<float>(world + kWorldValueB);
        store<float>(frame[kLocalZ], load<float>(team + kTeamRows + 4 * static_cast<uint8_t>(row)) * kEdge);
        store<float>(frame[kLocalX], load<float>(team + kTeamLine3) * kPointScale);
        const uint32_t ball = load<uint32_t>(world + kWorldBall);
        const float dz = ballZ - load<float>(frame[kLocalZ]);
        const float dx = load<float>(ball + kBallX) - load<float>(frame[kLocalX]);
        const uint32_t angle = static_cast<uint16_t>(context_angle(context, dx, dz));
        store<uint32_t>(frame[kLocalAi], angle);
        const math::SineCosine toward = math::fsca_sin_cos(angle);
        store<float>(frame[kLocalSin], toward.sin);
        store<float>(frame[kLocalCos], toward.cos);
        store<float>(frame[kLocalZ], kHalf * load<float>(frame[kLocalCos]) + load<float>(frame[kLocalZ]));
        return finish();
    }
    if (load<int8_t>(holder + kPlayerTeam) == load<int8_t>(player + kPlayerTeam)) return 0;
    if (modeAt(holderX, 0.0f) != 3) return 0;
    const auto rank = [&](uint32_t field) {
        return load<float>(load<uint32_t>(playerAt(load<uint32_t>(other + field)) + kPlayerAi) + kAiRank);
    };
    const float first = rank(kOtherFirst), second = rank(kOtherSecond), third = rank(kOtherThird);
    uint32_t chosen;
    if (second > first && third > first)
        chosen = kOtherFirst;
    else
        chosen = third > second ? kOtherSecond : kOtherThird;
    offsetFrom(playerAt(load<uint32_t>(other + chosen)));
    return finish();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BC828, ai_polar_candidate_scan, game::player::polar_candidate_scan)
