// The camera that follows a player (the match state's s16 at +20 is 2 in the set-piece view): its target comes from
// the player's position, and the replay camera's offset from the player.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kCtxTeamRecord = 12, kCtxStadium = 36, kCtxState = 52, kCtxSides = 76, kCtxPlayers = 196;
constexpr uint32_t kStateViewMode = 20;   // s16
constexpr int16_t kPlayerView = 2;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // player record: position floats
constexpr uint32_t kCamTargetX = 24, kCamTargetY = 28, kCamTargetZ = 32;
constexpr uint32_t kCamActive = 92;   // u8

bool player_view(ContextPointer context) {
    return load<int16_t>(load<uint32_t>(context.address + kCtxState) + kStateViewMode) == kPlayerView;
}

// The player record of player number `number`.
uint32_t player(ContextPointer context, uint32_t number) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * number);
}

// Copies the player's x and z (as bits) to the camera's target.
void target_player_ground(uint32_t camera, uint32_t record) {
    store<uint32_t>(camera + kCamTargetX, load<uint32_t>(record + kPlayerX));
}

}  // namespace

// camera_update_follow_target(camera): outside the player view, does nothing while the match state's word at +32
// exceeds the word at 0C2E482C. Otherwise marks the camera active and aims it at a player - in the player view the
// one named by word +4 of the side record (context +76) of the side the team record's s8 at +10 does not pick, with
// the target height 1.0 when the stadium's byte at +2 is set, else 1.5, then classifies the target and follows it
// at 0.5; else player number (the word at 0C2E4820 + 4 * the word at 0C2E4830) at height 1.0. Then updates the
// player movement for the camera (a tail call).
void update_follow_target(uint32_t camera, ContextPointer context) {
    constexpr uint32_t kFollowLimit = 0x0C2E482C;    // s32
    constexpr uint32_t kFollowSlot = 0x0C2E4830;     // u32 index into the list below
    constexpr uint32_t kFollowPlayers = 0x0C2E4820;  // u32 player numbers
    constexpr uint32_t kClassifyTarget = 0x0C0794AE;  // camera_classify_target(camera)
    constexpr uint32_t kSmoothFollow = 0x0C079968;    // camera_smooth_follow(camera, rate)
    constexpr uint32_t kUpdateMovement = 0x0C079F2C;  // player_update_movement(camera)
    constexpr float kRaisedHeight = 1.0f, kLowHeight = 1.5f, kFollowRate = 0.5f;
    {
        GuestFrame frame(8);   // saved r13 and pr
        const uint32_t state = load<uint32_t>(context.address + kCtxState);
        if (load<int16_t>(state + kStateViewMode) != kPlayerView &&
            load<int32_t>(state + 32) > load<int32_t>(kFollowLimit))
            return;
        store<uint8_t>(camera + kCamActive, 1);
        if (player_view(context)) {
            const int32_t side = load<int8_t>(load<uint32_t>(context.address + kCtxTeamRecord) + 10);
            const uint32_t sideRecord =
                load<uint32_t>(context.address + kCtxSides + (static_cast<uint32_t>(1 - side) << 2));
            const uint32_t record = player(context, load<uint32_t>(sideRecord + 4));
            const bool raised = load<int8_t>(load<uint32_t>(context.address + kCtxStadium) + 2) != 0;
            store<float>(camera + kCamTargetY, raised ? kRaisedHeight : kLowHeight);
            target_player_ground(camera, record);
            store<uint32_t>(camera + kCamTargetZ, load<uint32_t>(record + kPlayerZ));
            call_game(kClassifyTarget, camera);
            call_game(kSmoothFollow, camera, kFollowRate);
        } else {
            const uint32_t number = load<uint32_t>(kFollowPlayers + 4 * load<uint32_t>(kFollowSlot));
            const uint32_t record = player(context, number);
            target_player_ground(camera, record);
            store<float>(camera + kCamTargetY, kRaisedHeight);
            store<uint32_t>(camera + kCamTargetZ, load<uint32_t>(record + kPlayerZ));
            g_cpu.fr.f[4] = kRaisedHeight;   // left in fr4 at the tail call, as the original's fldi1 did
        }
    }
    tail_call_game(kUpdateMovement, camera);
}

// camera_replay_adjust_toward_player(offset): in the player view sets the replay camera's offset - (0, 3.17, 26) when
// the stadium's byte at +2 is set, else (-5.2, 1.48, 26.5); otherwise places it with camera_replay_place_toward
// (offset, 0, 5, 40, 5) as a tail call.
void replay_adjust_toward_player(uint32_t offset, ContextPointer context) {
    constexpr uint32_t kPlaceToward = 0x0C0D33E0;   // camera_replay_place_toward(offset, a, b, c, d)
    if (player_view(context)) {
        if (load<int8_t>(load<uint32_t>(context.address + kCtxStadium) + 2) != 0) {
            store<float>(offset + 0, 0.0f);
            store<float>(offset + 4, 0x1.95c28ep+1f);    // 3.17 (0x404AE147)
            store<float>(offset + 8, 26.0f);
        } else {
            store<float>(offset + 0, -0x1.4cccccp+2f);   // -5.2 (0xC0A66666)
            store<float>(offset + 4, 0x1.7ae146p+0f);    // 1.48 (0x3FBD70A3)
            store<float>(offset + 8, 26.5f);
        }
        return;
    }
    tail_call_game(kPlaceToward, offset, 0.0f, 5.0f, 40.0f, 5.0f);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0D75D4, camera_update_follow_target, game::camera::update_follow_target)
VS2_GAME_FUNCTION(0x0C0D76B8, camera_replay_adjust_toward_player, game::camera::replay_adjust_toward_player)
