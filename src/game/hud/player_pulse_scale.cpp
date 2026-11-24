// The pulsing scale of the player drawn for a side's tenth slot in the match players' frame (match_players_frame_update,
// role 8): each side keeps a scale and its rate of change. On slow frames (the byte at 0C2E45E2) the scale springs
// around 0.9..0.91 - the rate grows by 0.0025 below 0.9, shrinks by 0.0025 above 0.91 and is damped by 0.95 - and jumps
// to 0.96 (at rest) whenever the player moved more than 0.1 since the last frame. A player whose state word (+8) is
// below 2 is held at 0.905.
#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawPlayerUnit = 0x0C0DC934;  // model_draw_player_unit_ctx(player, value, scale)

constexpr uint32_t kSideScales = 0x0C2C033C;  // float per side
constexpr uint32_t kSideScaleRates = 0x0C2C0344;  // float per side
constexpr uint32_t kSlowFrame = 0x0C2E45E2;  // u8: non-zero on the frames that complete a whole frame

// The player.
constexpr uint32_t kState = 8;  // u32
constexpr uint32_t kPreviousX = 1136, kPreviousZ = 1144, kX = 1148, kZ = 1156;  // floats
constexpr uint32_t kDrawValue = 14;  // s8, passed on to the drawer
constexpr uint32_t kFirstActiveState = 2;

constexpr float kHeldScale = 0x1.cf5c28p-1f;  // 0.905 (0x3F67AE14)
constexpr float kRateStep = 0x1.47ae14p-9f;  // 0.0025 (0x3B23D70A)
constexpr float kLowScale = 0x1.ccccccp-1f;  // 0.9 (0x3F666666)
constexpr float kHighScale = 0x1.d1eb84p-1f;  // 0.91 (0x3F68F5C2)
constexpr float kRateDamping = 0x1.e66666p-1f;  // 0.95 (0x3F733333)
constexpr float kMovedSquared = 0x1.47ae14p-7f;  // 0.01 (0x3C23D70A)
constexpr float kMovingScale = 0x1.eb851ep-1f;  // 0.96 (0x3F75C28F)

constexpr uint32_t kFrameBytes = 20;  // r13..r10 and fr15

}  // namespace

// model_draw_player_pulsing @0C08CE3E(player, side): updates the side's pulsing scale (see above) and draws the player
// with it (model_draw_player_unit_ctx, a tail call, with the player's byte +14).
void draw_player_pulsing(uint32_t player, uint32_t side) {
    const uint32_t scale = kSideScales + 4 * side, rate = kSideScaleRates + 4 * side;
    {
        const GuestFrame frame(kFrameBytes);
        if (load<uint32_t>(player + kState) < kFirstActiveState) {
            store<float>(scale, kHeldScale);
            store<float>(rate, 0.0f);
        } else if (load<uint8_t>(kSlowFrame) != 0) {
            if (kLowScale > load<float>(scale)) store<float>(rate, load<float>(rate) + kRateStep);
            if (load<float>(scale) > kHighScale) store<float>(rate, load<float>(rate) - kRateStep);
            store<float>(rate, load<float>(rate) * kRateDamping);
            store<float>(scale, load<float>(scale) + load<float>(rate));
            // The planar move since the last frame, through fipr as the original computes it.
            const float moved =
                gfx::vector_unit::planar_length_squared(load<float>(player + kX) - load<float>(player + kPreviousX),
                                                        load<float>(player + kZ) - load<float>(player + kPreviousZ));
            if (moved > kMovedSquared) {
                store<float>(scale, kMovingScale);
                store<float>(rate, 0.0f);
            }
        }
    }
    tail_call_game(kDrawPlayerUnit, player, static_cast<int32_t>(load<int8_t>(player + kDrawValue)),
                   load<float>(scale));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08CE3E, model_draw_player_pulsing, game::hud::draw_player_pulsing)
