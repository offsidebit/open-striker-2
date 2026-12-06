// Pose steps of the AI state code (ai_state_code_step's kPoseStepB/C/E/F): each picks the point a player should
// take - from its team's depth +72, the match state's focus player or its AI partner +500 - and runs
// player_probe_advance_to_anim_limit toward it, or places the player there directly.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kProbeAdvance = 0x0C068308;  // player_probe_advance_to_anim_limit(probe, player, angle, limit, x, z)
constexpr uint32_t kProbeHelper = 0x0C0BC33C;   // ai_state_probe_helper(player, other)

constexpr uint32_t kCtxActionRecord = 28;   // pointer: byte +204 is the current action code
constexpr uint32_t kActionCode = 204;
constexpr uint32_t kCtxSlotFlags = 40;      // pointer: bytes +16 indexed by a player's s8 +12
constexpr uint32_t kSlotFlags = 16;
constexpr uint32_t kCtxPoseObjects = 56;    // pointer: object pointers indexed by a player's s16 +68
constexpr uint32_t kStateFocus = 176;       // match state: player number

// Player record.
constexpr uint32_t kPlayerNumber = 12;      // s8
constexpr uint32_t kPlayerTeam = 14;        // s8
constexpr uint32_t kPlayerFlags = 24;       // word: bit 1 mirrors the turn
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerPose = 68;        // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerPrevX = 1148, kPlayerPrevZ = 1156;
constexpr uint32_t kPlayerAnimTime = 1184, kPlayerAnimLimit = 1188, kPlayerBlend = 1192;
constexpr uint32_t kTeamDepth = 72;         // float of the team record

// AI record.
constexpr uint32_t kAiProbe = 628;          // the probe record handed to player_probe_advance_to_anim_limit
constexpr uint32_t kAiPartner = 500;        // word: player number
constexpr uint32_t kAiTurn = 648;           // word
constexpr uint32_t kAiPointX = 512, kAiPointZ = 516;

constexpr uint32_t kPoseFlagByte = 0x0C2E6760;  // u8
constexpr int32_t kNoLimit = 32767;

uint32_t ai_of(uint32_t player) { return load<uint32_t>(player + Player::kTeamPointer); }

void mark_slot(uint32_t player, ContextPointer context) {
    const uint32_t flags = context_word(context, kCtxSlotFlags) + kSlotFlags;
    store<uint8_t>(flags + signed_index(load<int8_t>(player + kPlayerNumber)), 1);
}

// The sine and cosine of `angle` (fsca), each scaled by `scale` in its frame slot.
void scaled_sin_cos(uint32_t angle, float scale, uint32_t sinSlot, uint32_t cosSlot) {
    const math::SineCosine sc = math::fsca_sin_cos(angle);
    store<float>(sinSlot, sc.sin);
    store<float>(cosSlot, sc.cos);
    store<float>(sinSlot, load<float>(sinSlot) * scale);
    store<float>(cosSlot, load<float>(cosSlot) * scale);
}

}  // namespace

// player_pose_step_anim_limit @0C0BBA6C (kPoseStepF): probes toward (31 limit) the point (depth * 53 + depth * 0.3,
// 5.76 + 0.4 for team 0 or 0.6) of the player's team depth +72; past 31 frames of animation it is placed there.
void pose_step_anim_limit(uint32_t player, ContextPointer context) {
    constexpr float kBaseZ = 0x1.70a3d6p+2f;   // 5.76 (0x40B851EB)
    constexpr float kTeam0Z = 0x1.999998p-2f;  // 0.4 (0x3ECCCCCC)
    constexpr float kTeam1Z = 0x1.333332p-1f;  // 0.6 (0x3F199999)
    constexpr float kDepthStep = 0x1.333332p-2f;  // 0.3 (0x3E999999)
    constexpr float kLimit = 31.0f;
    // r13, fr13..fr15, pr and one local (the AI record).
    const GuestFrame frame(24);
    const MatchContext ctx(context);
    const int8_t side = load<int8_t>(player + kPlayerTeam);
    const uint32_t team = ctx.team(side);
    store<uint32_t>(frame[0], ai_of(player));
    const float depth = load<float>(team + kTeamDepth);
    float x = depth * 53.0f;
    const float z = kBaseZ + (side == 0 ? kTeam0Z : kTeam1Z);
    x = kDepthStep * depth + x;
    call_game(kProbeAdvance, load<uint32_t>(frame[0]) + kAiProbe, player, kNoLimit, kLimit, x, z, context);
    if (load<float>(player + kPlayerAnimTime) > kLimit) {
        store<float>(player + kPlayerX, x);
        store<float>(player + kPlayerZ, z);
        store<int32_t>(player + kPlayerHeading, kNoLimit);
    }
}

// player_pose_step_bounded @0C0BC246 (kPoseStepC): pose 906 past 60 frames sets the pose flag byte to 1 (unless it
// is 2); pose 33 probes, with the animation limit +1188, toward the point 0.4 short of (depth * 52.47, 33.74 or 33.7
// by the depth's sign) on the line from the player.
void pose_step_bounded(uint32_t player, ContextPointer context) {
    constexpr float kDepthScale = 0x1.a3c28ep+5f;  // 52.47 (0x4251E147)
    constexpr float kNegativeZ = 0x1.0deb84p+5f;   // 33.74 (0x4206F5C2)
    constexpr float kPositiveZ = 0x1.0d9998p+5f;   // 33.7 (0x4206CCCC)
    constexpr float kBack = -0x1.999998p-2f;       // -0.4 (0xBECCCCCC)
    // r13, fr14, fr15, pr and 12 bytes of locals: sine, cosine and the AI record.
    const GuestFrame frame(28);
    const int16_t pose = load<int16_t>(player + kPlayerPose);
    if (pose == 906 && load<float>(player + kPlayerAnimTime) > 60.0f && load<uint8_t>(kPoseFlagByte) != 2) {
        store<uint8_t>(kPoseFlagByte, 1);
        return;
    }
    if (pose != 33) return;
    const MatchContext ctx(context);
    store<uint32_t>(frame[8], ai_of(player));
    float x = load<float>(ctx.team(load<int8_t>(player + kPlayerTeam)) + kTeamDepth) * kDepthScale;
    float z = 0.0f > x ? kNegativeZ : kPositiveZ;
    const int16_t angle = static_cast<int16_t>(
        context_angle(context, x - load<float>(player + kPlayerX), z - load<float>(player + kPlayerZ)));
    scaled_sin_cos(static_cast<uint16_t>(angle), kBack, frame[0], frame[4]);
    x = x + load<float>(frame[0]);
    z = z + load<float>(frame[4]);
    call_game(kProbeAdvance, load<uint32_t>(frame[8]) + kAiProbe, player, static_cast<int32_t>(angle),
              load<float>(player + kPlayerAnimLimit), x, z, context);
}

// player_pose_step_advance @0C0BBAF2 (kPoseStepE): faces the AI partner +500 and, while the animation (+1184) is
// under 30 frames for action code 30 (else 120), probes toward a blend of the two positions (4.8 of the partner's
// and 0.2 of its own when it is the focus player, the reverse otherwise, times 0.2) 0.172 short along the facing;
// later it takes the facing and sits halfway between them, published at the AI's point +512. Action code 31 past 120
// frames does nothing more; the focus player first runs ai_state_probe_helper.
void pose_step_advance(uint32_t player, ContextPointer context) {
    constexpr float kBack = -0x1.604188p-3f;  // -0.172 (0xBE3020C4)
    constexpr float kMain = 0x1.333332p+2f;   // 4.8 (0x40999999)
    constexpr float kSide = 0x1.999998p-3f;   // 0.2 (0x3E4CCCCC)
    // r10..r13, fr14, fr15, pr and 12 bytes of locals: sine, cosine and the heading.
    const GuestFrame frame(40);
    const MatchContext ctx(context);
    const uint32_t ai = ai_of(player);
    const uint32_t partner = ctx.player(load<int32_t>(ai + kAiPartner));
    const int16_t angle = static_cast<int16_t>(
        context_angle(context, load<float>(partner + kPlayerX) - load<float>(player + kPlayerX),
                      load<float>(partner + kPlayerZ) - load<float>(player + kPlayerZ)));
    const uint8_t code = load<uint8_t>(context_word(context, kCtxActionRecord) + kActionCode);
    const float time = load<float>(player + kPlayerAnimTime);
    const float window = code == 30 ? 30.0f : 120.0f;
    const uint32_t heading = static_cast<uint16_t>(angle);
    const math::SineCosine sc = math::fsca_sin_cos(heading);
    store<uint32_t>(frame[8], heading);
    store<float>(frame[0], sc.sin);
    store<float>(frame[4], sc.cos);
    store<float>(frame[0], load<float>(frame[0]) * kBack);
    store<float>(frame[4], load<float>(frame[4]) * kBack);
    mark_slot(player, context);
    if (code == 31 && time > 120.0f) return;
    const auto isFocus = [&] {
        return static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)) == load<int32_t>(ctx.state() + kStateFocus);
    };
    if (isFocus()) call_game(kProbeHelper, player, partner);
    if (window > time) {
        float x, z;
        if (isFocus()) {
            x = kSide * (kMain * load<float>(partner + kPlayerX) + load<float>(player + kPlayerX) * kSide) +
                load<float>(frame[0]);
            z = kSide * (kMain * load<float>(partner + kPlayerZ) + load<float>(player + kPlayerZ) * kSide) +
                load<float>(frame[4]);
        } else {
            x = kSide * (kSide * load<float>(partner + kPlayerX) + load<float>(player + kPlayerX) * kMain) +
                load<float>(frame[0]);
            z = kSide * (kSide * load<float>(partner + kPlayerZ) + load<float>(player + kPlayerZ) * kMain) +
                load<float>(frame[4]);
        }
        call_game(kProbeAdvance, ai + kAiProbe, player, static_cast<int32_t>(angle), 30.0f, x, z, context);
        return;
    }
    store<uint32_t>(player + kPlayerHeading, load<uint32_t>(frame[8]));
    store<float>(player + kPlayerX,
                 0.5f * (load<float>(partner + kPlayerX) + load<float>(player + kPlayerX)) + load<float>(frame[0]));
    store<float>(ai + kAiPointX, load<float>(player + kPlayerX));
    store<float>(player + kPlayerZ,
                 0.5f * (load<float>(partner + kPlayerZ) + load<float>(player + kPlayerZ)) + load<float>(frame[4]));
    store<float>(ai + kAiPointZ, load<float>(player + kPlayerZ));
}

// player_pose_step_code @0C0BBCB8 (kPoseStepB): by the current action code, for the pose object of the player's
// pose +68 (its word +0 a pose id):
//  * 7: pose 552 probes (65 frames, the heading +44 turned by the AI's +648) toward the focus player's point ahead of
//    it (x + 0.38 * depth, z + 0.22) and then moves the player with the focus player's step; pose 551 copies that
//    point and the focus player's heading.
//  * 23: poses 627 and 635 probe (60 frames) toward the point 1.6 (the AI partner, else 2.4) short of the focus
//    player, after the blend +1192 is set from the animation time past 60; other poses probe toward (0, 0).
//  * 8, for the focus player's AI partner: pose 552 probes with the pose's limit +96 and pose 33 with 20 frames (or
//    is placed directly past 20) toward the team's depth point near the goal, heading 36408 for team 1, else 29127.
void pose_step_code(uint32_t player, ContextPointer context) {
    constexpr float kAheadX = 0x1.851eb8p-2f;    // 0.38 (0x3EC28F5C)
    constexpr float kAheadZ = 0x1.c28f5cp-3f;    // 0.22 (0x3E6147AE)
    constexpr float kBlendStep = 0x1.111110p-7f;  // 1/120 (0x3C088888)
    constexpr float kNearBack = 0x1.999998p+0f;  // 1.6 (0x3FCCCCCC)
    constexpr float kFarBack = 0x1.333332p+1f;   // 2.4 (0x40199999)
    constexpr float kTeam0Z = 0x1.70a3d6p+2f;    // 5.76 (0x40B851EB)
    constexpr float kTeam1Z = 0x1.63d708p+2f;    // 5.56 (0x40B1EB84)
    constexpr float kDepthScale = 0x1.b33332p-1f;  // 0.85 (0x3F599999)
    constexpr float kTurnBack = -0x1.333332p+0f;   // -1.2 (0xBF999999)
    constexpr float kTeam0Back = -0x1.999998p-1f;  // -0.8 (0xBF4CCCCC)
    constexpr float kTeam0Step = 0x1.999998p-1f;   // 0.8 (0x3F4CCCCC)
    constexpr float kTeam1Step = 0x1.333332p+0f;   // 1.2 (0x3F999999)
    constexpr float kSettledBlend = 0x1.666666p-1f;  // 0.7 (0x3F333333)
    // r9..r13, fr14, fr15, pr and 12 bytes of locals: two scaled trig values and the partner number.
    const GuestFrame frame(44);
    const MatchContext ctx(context);
    const uint32_t ai = ai_of(player);
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    const uint32_t focusAi = ai_of(focus);
    const uint32_t team = ctx.team(load<uint8_t>(focus + kPlayerTeam));
    const uint32_t pose =
        load<uint32_t>(context_word(context, kCtxPoseObjects) + 4 * static_cast<uint32_t>(
                                                                       load<int16_t>(player + kPlayerPose)));
    store<uint32_t>(frame[8], load<uint32_t>(focusAi + kAiPartner));
    const uint8_t code = load<uint8_t>(context_word(context, kCtxActionRecord) + kActionCode);
    const float time = load<float>(player + kPlayerAnimTime);
    mark_slot(player, context);
    const uint32_t probe = ai + kAiProbe;

    if (code == 7) {
        if (load<int32_t>(pose) == 552) {
            const float x = kAheadX * load<float>(team + kTeamDepth) + load<float>(focus + kPlayerX);
            const float z = load<float>(focus + kPlayerZ) + kAheadZ;
            const int32_t heading = load<int32_t>(player + kPlayerHeading);
            const int32_t turn = load<int32_t>(ai + kAiTurn);
            const uint32_t magnitude =
                static_cast<uint16_t>(turn >= 0 ? static_cast<uint32_t>(turn) : 0u - static_cast<uint32_t>(turn));
            const uint32_t offset =
                ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0 ? 0u - magnitude : magnitude;
            call_game(kProbeAdvance, probe, player, static_cast<int32_t>(static_cast<uint32_t>(heading) + offset),
                      65.0f, x, z, context);
            const float stepX = load<float>(focus + kPlayerX) - load<float>(focus + kPlayerPrevX);
            store<float>(player + kPlayerX, load<float>(player + kPlayerX) + stepX);
            const float stepZ = load<float>(focus + kPlayerZ) - load<float>(focus + kPlayerPrevZ);
            store<float>(player + kPlayerZ, load<float>(player + kPlayerZ) + stepZ);
        } else if (load<int32_t>(pose) == 551) {
            store<uint32_t>(player + kPlayerHeading, static_cast<uint16_t>(load<uint32_t>(focus + kPlayerHeading)));
            store<float>(player + kPlayerX, kAheadX * load<float>(team + kTeamDepth) + load<float>(focus + kPlayerX));
            store<float>(player + kPlayerZ, load<float>(focus + kPlayerZ) + kAheadZ);
        }
        return;
    }

    if (code == 23) {
        constexpr float kLimit = 60.0f;
        const uint16_t id = static_cast<uint16_t>(load<uint32_t>(pose));
        if (id != 627 && id != 635) {
            call_game(kProbeAdvance, probe, player, 0, kLimit, 0.0f, 0.0f, context);
            return;
        }
        const float back = static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)) == load<int32_t>(frame[8])
                               ? kNearBack
                               : kFarBack;
        if (kLimit > time) store<float>(player + kPlayerBlend, kBlendStep * (time + -60.0f) + 1.0f);
        const int16_t angle = static_cast<int16_t>(
            context_angle(context, load<float>(focus + kPlayerX) - load<float>(player + kPlayerX),
                          load<float>(focus + kPlayerZ) - load<float>(player + kPlayerZ)));
        // The sine goes to the second slot and the cosine to the first here.
        scaled_sin_cos(static_cast<uint16_t>(angle), -back, frame[4], frame[0]);
        const float x = load<float>(focus + kPlayerX) + load<float>(frame[4]);
        const float z = load<float>(focus + kPlayerZ) + load<float>(frame[0]);
        call_game(kProbeAdvance, probe, player, static_cast<int32_t>(angle), kLimit, x, z, context);
        return;
    }

    if (code != 8) return;
    if (static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)) != load<int32_t>(focusAi + kAiPartner)) return;
    const int8_t side = load<int8_t>(player + kPlayerTeam);
    float z = side == 0 ? kTeam0Z : kTeam1Z;
    float x = load<float>(team + kTeamDepth) * 53.0f;
    const int32_t heading = side == 1 ? 36408 : 29127;
    const uint32_t facing = static_cast<uint16_t>(heading);
    if (load<int32_t>(pose) == 552) {
        scaled_sin_cos(facing, kTurnBack, frame[4], frame[0]);
        x = x + (-(load<float>(team + kTeamDepth) * kDepthScale) + load<float>(frame[4]));
        const float back = (load<int8_t>(player + kPlayerTeam) == 0 ? kTeam0Back : kTurnBack) - load<float>(frame[0]);
        z = z - back;
        call_game(kProbeAdvance, probe, player, heading, load<float>(pose + 96), x, z, context);
        return;
    }
    if (load<int32_t>(pose) != 33) return;
    x = x + -(load<float>(team + kTeamDepth) * kDepthScale);
    z = z + (load<int8_t>(player + kPlayerTeam) == 0 ? kTeam0Step : kTeam1Step);
    constexpr float kLimit = 20.0f;
    if (time > kLimit) {
        store<float>(player + kPlayerX, x);
        store<float>(player + kPlayerZ, z);
        store<uint32_t>(player + kPlayerHeading, facing);
    } else {
        call_game(kProbeAdvance, probe, player, heading, kLimit, x, z, context);
    }
    store<float>(player + kPlayerBlend, kSettledBlend);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BBA6C, player_pose_step_anim_limit, game::player::pose_step_anim_limit)
VS2_GAME_FUNCTION(0x0C0BC246, player_pose_step_bounded, game::player::pose_step_bounded)
VS2_GAME_FUNCTION(0x0C0BBAF2, player_pose_step_advance, game::player::pose_step_advance)
VS2_GAME_FUNCTION(0x0C0BBCB8, player_pose_step_code, game::player::pose_step_code)
