// Lining up a pair of players: the one further along x faces the point (+-10, -34) and his partner is placed next
// to him (0.59 along the facing direction's cosine/sine pair, 0.04 across it), facing the same way. Both are given
// an action request; a player carrying flag 0x2000 stops the line-up and the pair get other requests instead.
#include <cstdint>
#include <utility>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {

// ai_check_pair_flag_2000(first, second): player numbers. Point and offsets in world units; the facing point's x is
// 10 for a player whose s8 +14 is 1, else -10.
void pair_line_up(uint32_t firstNumber, uint32_t secondNumber, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;   // r11..r13, fr12..fr15, pr and 16 bytes of locals
    constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;   // ball_set_action_request(ai, actions, param, extra)
    constexpr uint32_t kFlaggedLeadActions = 0x0C139CF0, kLeadActions = 0x0C139D10, kPartnerActions = 0x0C139D30;
    constexpr uint32_t kRequestParam = 15, kRequestExtra = 5;

    constexpr uint32_t kPlayerFlags = 24;          // word
    constexpr uint32_t kFlagNoLineUp = 0x2000;
    constexpr uint32_t kPlayerNumber = 12;         // s8
    constexpr uint32_t kPlayerSide = 14;           // s8: 1 faces the point at x = +10
    constexpr uint32_t kPlayerHeading = 44;        // word: binary angle
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kPlayerAi = 0xD00;
    constexpr uint32_t kAiPartner = 500;           // word: the partner's player number

    constexpr float kFacingX = 10.0f, kFacingZ = -34.0f;
    constexpr float kAlong = -0.59f;               // 0xBF170A3D
    constexpr float kAside = -0.04f;               // 0xBD23D70A

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    uint32_t lead = match.player(static_cast<int32_t>(firstNumber));
    uint32_t partner = match.player(static_cast<int32_t>(secondNumber));
    uint32_t leadAi = load<uint32_t>(lead + kPlayerAi);
    uint32_t partnerAi = load<uint32_t>(partner + kPlayerAi);
    if ((load<uint32_t>(lead + kPlayerFlags) & kFlagNoLineUp) == kFlagNoLineUp ||
        (load<uint32_t>(partner + kPlayerFlags) & kFlagNoLineUp) == kFlagNoLineUp) {
        call_game(kSetActionRequest, leadAi, kFlaggedLeadActions, kRequestParam, kRequestExtra);
        call_game(kSetActionRequest, partnerAi, kLeadActions, kRequestParam, kRequestExtra);
        return;
    }
    if (load<float>(partner + kPlayerX) > load<float>(lead + kPlayerX)) {
        std::swap(lead, partner);
        std::swap(leadAi, partnerAi);
    }

    store<int32_t>(partnerAi + kAiPartner, load<int8_t>(lead + kPlayerNumber));
    const float x = load<float>(lead + kPlayerX);
    const float z = load<float>(lead + kPlayerZ);
    call_game(kSetActionRequest, leadAi, kLeadActions, kRequestParam, kRequestExtra);
    call_game(kSetActionRequest, partnerAi, kPartnerActions, kRequestParam, kRequestExtra);

    const float facingX = load<int8_t>(lead + kPlayerSide) == 1 ? kFacingX : -kFacingX;
    const uint32_t heading = static_cast<uint32_t>(context_angle(context, facingX - x, kFacingZ - z)) & 0xFFFF;
    store<float>(lead + kPlayerX, x);
    store<float>(lead + kPlayerZ, z);
    g_cpu.fpul = heading;
    const math::SineCosine facing = math::fsca_sin_cos(heading);
    store<float>(partner + kPlayerX, x + facing.cos * kAlong + facing.sin * kAside);
    store<float>(partner + kPlayerZ, z - facing.sin * kAlong + facing.cos * kAside);
    store<uint32_t>(lead + kPlayerHeading, heading);
    store<uint32_t>(partner + kPlayerHeading, heading);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B8206, player_pair_line_up, game::player::pair_line_up)
