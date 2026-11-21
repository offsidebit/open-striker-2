// AI test whether a player's heading points into the goal mouth (tentative name from the original analysis:
// player_target_offset_check). The player's position is mirrored to the attacking side by the team's side flag
// (+48), and the angles to the two posts (x 52.375, z -3.785 and +3.785) come from the context object's (r14) angle
// routine. The heading tests depend on which half of the pitch (z sign) the player is in and on the team's per-half
// flags (+58 for z > 0, +59 otherwise).
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kTeamHeadingOffset = 56;   // s16 added to the player's heading
constexpr uint32_t kTeamMirrored = 48;        // s8: non-zero mirrors the position
constexpr uint32_t kTeamFlagUpper = 58;       // s8: used when z > 0
constexpr uint32_t kTeamFlagLower = 59;       // s8: used otherwise
constexpr uint32_t kAiHeading = 52;           // word
constexpr uint32_t kPlayerTeam = 14;          // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr float kGoalLineX = 52.375f;            // (0x42518000)
constexpr float kPostZ = 0x1.e47aep+1f;          // game value 3.78499985 (0x40723D70)

// Angle (sign-extended 16 bits) by the context's routine (its first word).
uint32_t post_angle(uint32_t ctx, float dx, float dz) {
    const int16_t angle = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(ctx), dx, dz));
    return static_cast<uint32_t>(static_cast<int32_t>(angle));
}

}  // namespace

// sub_0c062f7a @0C062F7A: 1 when the heading of `ai` (offset by the team) aims into the goal for `player`, else 0.
int32_t heading_on_goal(uint32_t ai, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(36);  // three saved registers, three floats, the return address and two local words
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
    const uint32_t heading =
        load<uint32_t>(ai + kAiHeading) + static_cast<uint32_t>(load<int16_t>(team + kTeamHeadingOffset));
    store<uint16_t>(frame[0], static_cast<uint16_t>(heading));

    const float x = load<int8_t>(team + kTeamMirrored) == 0 ? load<float>(player + kPlayerX)
                                                             : -load<float>(player + kPlayerX);
    const float z = load<int8_t>(team + kTeamMirrored) == 0 ? load<float>(player + kPlayerZ)
                                                             : -load<float>(player + kPlayerZ);
    const float toLine = kGoalLineX - x;
    const uint32_t nearPost = post_angle(ctx, toLine, -kPostZ - z);
    store<uint16_t>(frame[4], static_cast<uint16_t>(nearPost));
    const uint32_t farPost = post_angle(ctx, toLine, kPostZ - z);

    const int32_t h = load<uint16_t>(frame[0]);
    const int8_t flag = load<float>(player + kPlayerZ) > 0.0f ? load<int8_t>(team + kTeamFlagUpper)
                                                             : load<int8_t>(team + kTeamFlagLower);
    if (flag == 0) {
        if (h >= 61439) return 1;
        if (!(h >= 12287)) return 1;
        if (!(h >= 12287)) return 0;
        if (h >= 20479) return 0;
        if (!(static_cast<int32_t>(farPost & 0xFFFF) >= 8191)) return 0;
        return 1;
    }
    if (!(h >= 36863) && h >= 20479) return 1;
    if (h > 20479) return 0;
    if (!(h > 12287)) return 0;
    if (static_cast<int32_t>(load<uint16_t>(frame[4])) > 24575) return 0;
    return 1;
}

// sub_0c0630a0 @0C0630A0: 1 when `heading` (a 16-bit angle) points between two posts, else 0. The posts are at
// x = 52.375 times the team's sign factor (+72, so on one of the goal lines) and z = 7.57 times the team's
// two post factors (+64, +68). Unless the context's +16 record has its +68 value above 40, the two directions to the
// posts are first opened by 45 degrees each (vec_rotate2_angle by +8191 and -8191). The heading lies between them
// when its cross products with the two directions differ in sign (or one is zero) and it points forward of both.
int32_t heading_between_posts(uint32_t /*unused*/, uint32_t player, uint32_t heading, ContextPointer context) {
    constexpr uint32_t kTeamPostFactorA = 64, kTeamPostFactorB = 68, kTeamDirection = 72;  // floats
    constexpr uint32_t kContextReach = 16, kReachValue = 68;  // a record of the context and its float
    constexpr float kPostScale = 0x1.E47AE0p+2f;  // game value 7.56999969 (twice the post's z)
    constexpr float kOpenLimit = 40.0f;
    constexpr int32_t kOpenAngle = 8191;
    constexpr uint32_t kRotate = 0x0C109EB0;  // vec_rotate2_angle(out, in, angle)
    // Locals: the two post directions (x, z, -1), the heading's (sin, cos, 1, angle), the position and the posts.
    constexpr uint32_t kToPostB = 0, kToPostA = 16, kDirection = 32, kDirectionScale = 40, kAngle = 44;
    constexpr uint32_t kPosition = 48, kPostB = 56, kPostA = 64;

    GuestFrame frame(76);  // return address and 72 bytes of locals
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
    store<float>(frame[kPostA], load<float>(team + kTeamDirection) * kGoalLineX);
    store<float>(frame[kPostA + 4], load<float>(team + kTeamPostFactorA) * kPostScale);
    store<float>(frame[kPostB], load<float>(team + kTeamDirection) * kGoalLineX);
    store<float>(frame[kPostB + 4], load<float>(team + kTeamPostFactorB) * kPostScale);
    store<float>(frame[kPosition], load<float>(player + kPlayerX));
    const math::SineCosine unit = math::fsca_sin_cos(heading & 0xFFFF);
    store<float>(frame[kPosition + 4], load<float>(player + kPlayerZ));
    const float one = 1.0f;
    store<float>(frame[kDirection], unit.sin);
    store<float>(frame[kDirection + 4], unit.cos);
    store<float>(frame[kDirection], load<float>(frame[kDirection]) * one);
    store<float>(frame[kDirection + 4], load<float>(frame[kDirection + 4]) * one);
    store<float>(frame[kDirectionScale], one);
    store<uint32_t>(frame[kAngle], heading);
    store<float>(frame[kToPostA], load<float>(frame[kPostA]) - load<float>(frame[kPosition]));
    store<float>(frame[kToPostA + 4], load<float>(frame[kPostA + 4]) - load<float>(frame[kPosition + 4]));
    store<float>(frame[kToPostA + 8], -one);
    store<float>(frame[kToPostB], load<float>(frame[kPostB]) - load<float>(frame[kPosition]));
    store<float>(frame[kToPostB + 4], load<float>(frame[kPostB + 4]) - load<float>(frame[kPosition + 4]));
    store<float>(frame[kToPostB + 8], -one);
    if (!(load<float>(load<uint32_t>(context.address + kContextReach) + kReachValue) > kOpenLimit)) {
        call_game<void>(kRotate, frame[kToPostA], frame[kToPostA], kOpenAngle);
        call_game<void>(kRotate, frame[kToPostB], frame[kToPostB], -kOpenAngle);
    }
    const float bx = load<float>(frame[kToPostB]);
    const float sine = load<float>(frame[kDirection]);
    const float az = load<float>(frame[kToPostA + 4]);
    const float cosine = load<float>(frame[kDirection + 4]);
    const float ax = load<float>(frame[kToPostA]);
    const float bz = load<float>(frame[kToPostB + 4]);
    const float crossA = sine * az - cosine * ax;
    const float crossB = sine * bz - cosine * bx;
    if (crossA * crossB > 0.0f) return 0;
    if (0.0f > sine * ax + cosine * az) return 0;
    if (0.0f > sine * bx + cosine * bz) return 0;
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C062F7A, ai_heading_on_goal, game::player::heading_on_goal)
VS2_GAME_FUNCTION(0x0C0630A0, ai_heading_between_posts, game::player::heading_between_posts)
