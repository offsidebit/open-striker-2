// The ground shadow of a player model (0C0DD01C): picks how detailed a shadow the player gets this frame and draws it.
//
// The shadow is the player's own model flattened onto the pitch along the direction of the light (camera table
// entry `light`, see camera_aim_at_point): mtx_build_ground_projection makes the current matrix that projection, and
// it is kept per light in the table at 0C2854C8 for the drawers. The detail comes from the camera distance of the
// player (+3768), his hide requests, the match phase and the number of shadows already drawn this frame:
//   0  the full shadow (model_draw_indexed_set10, 10 parts)
//   1  a reduced shadow (model_draw_indexed_set6, 6 parts)
//   2  a plain blob (model_draw_ground_shadow)
// Some rules leave the choice to the distance zone of the light instead (3, 4 and 5 below).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kAimAtPoint = 0x0C0DCB08;         // camera_aim_at_point(light, x, z): zone 0..6, -1 when too far
constexpr uint32_t kBuildGroundProjection = 0x0C0DCC18;  // mtx_build_ground_projection(height, x, z)
constexpr uint32_t kDrawFullShadow = 0x0C0DCFA0;     // model_draw_indexed_set10(player, zone, matrix)
constexpr uint32_t kDrawReducedShadow = 0x0C0DCF24;  // model_draw_indexed_set6(player, zone, matrix)
constexpr uint32_t kDrawBlobShadow = 0x0C0DCDC4;     // model_draw_ground_shadow(player, zone, matrix)

// Game globals the choice reads.
constexpr uint32_t kShadowMatrices = 0x0C2854C8;     // 64-byte matrix per light
constexpr uint32_t kShadowsThisFrame = 0x0C2C0250;   // s32, counts the calls (cleared each frame)
constexpr uint32_t kShadowPass = 0x0C2E48F8;         // s8: the second pass of the player refresh
constexpr uint32_t kReplayMode = 0x0C29E168;         // s8: 5 while a replay plays
constexpr uint32_t kFarOut = 0x0C285C28;             // s8
constexpr uint32_t kPhaseGroupA = 0x0C285C29;        // s8
constexpr uint32_t kPhaseGroupB = 0x0C285C2A;        // s8
constexpr uint32_t kHalfLevelFlag = 0x0C285C2B;      // s8
constexpr uint32_t kReplayKind = 0x0C285C34;         // s32
constexpr uint32_t kMidDistance = 0x0C285C48;        // float
constexpr uint32_t kNearDistance = 0x0C285C4C;       // float
constexpr uint32_t kFarDistance = 0x0C285C50;        // float

// The match context (r14) and its clock record (+52).
constexpr uint32_t kContextClock = 52;
constexpr uint32_t kClockMode = 4;    // s16
constexpr uint32_t kClockPhase = 16;  // s16
constexpr uint32_t kClockTicks = 32;  // s32

constexpr int16_t kPhaseKickOff = 25;   // with fewer than 4000 ticks: no shadow work at all
constexpr int32_t kKickOffTicks = 4000;
constexpr int32_t kShadowsPerPass = 16;  // in the second pass, outside replays
constexpr float kSquadLimit = 4.0f;    // 0x40800000

// The fields of the player record used here.
class ShadowPlayer : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int8_t role() const { return load<int8_t>(at(13)); }
    int8_t modelSet() const { return load<int8_t>(at(20)); }
    uint32_t squad() const { return load<uint32_t>(at(3328)); }  // the player's team-side record
    float cameraDistance() const { return load<float>(at(3768)); }
    int8_t hidden() const { return load<int8_t>(at(3772)); }
    int8_t hiddenReplay() const { return load<int8_t>(at(3773)); }
};

// Two floats of the squad record, compared with kSquadLimit (lists.cpp compares +148 with 6, or 4 when kFarOut is set).
constexpr uint32_t kSquadValueA = 148, kSquadValueB = 164;

enum Detail : int8_t {
    kFull = 0,
    kReduced = 1,
    kBlob = 2,
    kByZoneNear = 3,   // the zone decides: 0..2 full, 3..5 reduced, 6 blob
    kByZoneMid = 4,    // 0..1 full, 2..3 reduced, 4..5 reduced in clock mode 1 (else blob), 6 blob
    kByZoneFar = 5,    // 0..2 full, 3 reduced, 4..5 reduced in clock mode 1 (else blob), 6 blob
};

int16_t clock_mode(uint32_t context) { return load<int16_t>(load<uint32_t>(context + kContextClock) + kClockMode); }

// What the frame state, the player and his squad (values read on entry) ask for.
int8_t choose_detail(ShadowPlayer player, uint32_t context, int8_t modelSet, float squadA, float squadB) {
    const bool secondPass = load<int8_t>(kShadowPass) != 0;
    const bool squadAboveLimit = squadA > kSquadLimit && squadB > kSquadLimit;

    if (load<int8_t>(kReplayMode) == 5 || clock_mode(context) == 6) {
        if (modelSet == 0) return kFull;
        if (modelSet == 1) return kReduced;
        return load<float>(kFarDistance) > player.cameraDistance() ? kReduced : kBlob;
    }
    if (load<int8_t>(kHalfLevelFlag) != 0) {
        if (!secondPass) return modelSet == 0 ? kFull : kBlob;
        const int8_t role = player.role();
        return role == 6 || role == 10 ? kByZoneNear : kBlob;
    }
    if (clock_mode(context) == 1) {
        if (!secondPass) {
            if (modelSet <= 0) return kFull;
            return modelSet > 2 ? kBlob : kReduced;
        }
        if (modelSet <= 0) return kByZoneNear;
        if (modelSet != 1) return kBlob;
        return load<int32_t>(kReplayKind) > 2 ? kReduced : kByZoneFar;
    }
    const bool mid = load<float>(kMidDistance) > player.cameraDistance() || player.hidden() != 0;
    const bool near = load<float>(kNearDistance) > player.cameraDistance();
    if (load<int16_t>(load<uint32_t>(context + kContextClock) + kClockPhase) == 9 || load<int8_t>(kPhaseGroupA) != 0) {
        if (secondPass) return modelSet == 0 ? kByZoneNear : kBlob;
        if (mid) return kFull;
        return near ? kReduced : kBlob;
    }
    if (load<int8_t>(kPhaseGroupB) != 0) {
        if (!secondPass) {
            if (mid) return kFull;
            return near ? kReduced : kBlob;
        }
        if (mid) return kByZoneNear;
        return near ? kByZoneFar : kBlob;
    }
    const int32_t replayKind = load<int32_t>(kReplayKind);
    if (!secondPass) {
        if (player.hidden() != 0) return kFull;
        if (replayKind == 0) return kReduced;
        if (load<int8_t>(kFarOut) == 0) {
            if (player.hiddenReplay() == 0) return kBlob;
            return squadAboveLimit ? kBlob : kReduced;
        }
        if (player.hiddenReplay() == 0) return kBlob;
        return squadA > kSquadLimit ? kBlob : kReduced;
    }
    if (player.hidden() != 0) return kByZoneNear;
    if (player.hiddenReplay() != 0) {
        if (load<int8_t>(kFarOut) == 0 && !squadAboveLimit) {
            if (replayKind == 0) return kByZoneMid;
            return replayKind == 1 || replayKind == 2 ? kByZoneFar : kBlob;
        }
        if (replayKind == 0) return kByZoneNear;
        if (replayKind == 1 && !squadAboveLimit) return kByZoneFar;
        if (replayKind == 2) return squadA > kSquadLimit ? kBlob : kByZoneFar;
        return kBlob;
    }
    if (modelSet > 1) return kBlob;
    if (load<int8_t>(kFarOut) == 0) return replayKind > 1 ? kBlob : kByZoneFar;
    return replayKind == 0 ? kByZoneFar : kBlob;
}

// The choices that depend on the light's distance zone (0..6).
int8_t resolve_by_zone(int8_t detail, int8_t zone, uint32_t context) {
    switch (detail) {
        case kByZoneNear:
            if (zone <= 2) return kFull;
            return zone > 5 ? kBlob : kReduced;
        case kByZoneMid:
            if (zone <= 1) return kFull;
            if (zone > 5) return kBlob;
            if (zone <= 3) return kReduced;
            return clock_mode(context) == 1 ? kReduced : kBlob;
        case kByZoneFar:
            if (zone <= 2) return kFull;
            if (zone > 5) return kBlob;
            if (zone <= 3) return kReduced;
            return clock_mode(context) == 1 ? kReduced : kBlob;
        default: return detail;
    }
}

}  // namespace

// model_draw_player_shadow(player, light, x, z): draws the shadow of `player`, standing at (x, z), cast by camera
// light `light`, and returns its detail (0..2), or 2 during the kick-off pause, -1 once the second pass has drawn its
// 16 shadows (outside replays), -2 when the light is too far. The original keeps its arguments and the values it
// reads on entry in a 32-byte frame under its saved return address; the frame is laid out the same way here.
int32_t draw_player_shadow(uint32_t player, uint32_t light, float x, float z, ContextPointer context) {
    vector_unit::require_single_moves("model_draw_player_shadow entered with FPSCR.SZ=1");
    const ShadowPlayer shadowPlayer(player);
    const int8_t lightIndex = static_cast<int8_t>(light);
    GuestFrame frame(36);
    store<uint32_t>(frame[32], g_cpu.pr);
    store<uint32_t>(frame[28], player);
    store<int8_t>(frame[27], lightIndex);
    store<float>(frame[20], x);
    store<float>(frame[16], z);
    const uint32_t squad = shadowPlayer.squad();
    store<uint32_t>(frame[12], squad);
    const float squadA = load<float>(squad + kSquadValueA);
    store<float>(frame[8], squadA);
    const float squadB = load<float>(squad + kSquadValueB);
    store<float>(frame[4], squadB);
    const int8_t modelSet = shadowPlayer.modelSet();
    store<int8_t>(frame[3], modelSet);

    const uint32_t clock = load<uint32_t>(context.address + kContextClock);
    if (load<int16_t>(clock + kClockPhase) == kPhaseKickOff && load<int32_t>(clock + kClockTicks) < kKickOffTicks)
        return kBlob;
    if (load<int8_t>(kShadowPass) != 0 && load<int8_t>(kReplayMode) != 5 &&
        load<int32_t>(kShadowsThisFrame) >= kShadowsPerPass)
        return -1;

    const int8_t zone = static_cast<int8_t>(call_game<int32_t>(kAimAtPoint, static_cast<int32_t>(lightIndex), x, z));
    store<int8_t>(frame[2], zone);
    if (zone == -1) return -2;
    g_cpu.fpul = static_cast<uint32_t>(static_cast<int32_t>(zone));   // the original converts it through FPUL
    call_game(kBuildGroundProjection, static_cast<float>(zone), x, z);
    const uint32_t matrix = kShadowMatrices + (static_cast<uint32_t>(static_cast<int32_t>(lightIndex)) << 6);
    vector_unit::store_matrix(matrix);
    store<int32_t>(kShadowsThisFrame, load<int32_t>(kShadowsThisFrame) + 1);

    int8_t detail = choose_detail(shadowPlayer, context.address, modelSet, squadA, squadB);
    store<int8_t>(frame[1], detail);
    detail = resolve_by_zone(detail, zone, context.address);
    store<int8_t>(frame[1], detail);

    const uint32_t drawer = detail == kFull      ? kDrawFullShadow
                            : detail == kReduced ? kDrawReducedShadow
                                                 : kDrawBlobShadow;
    call_game(drawer, player, static_cast<int32_t>(zone), matrix);
    return detail;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0DD01C, model_draw_player_shadow, game::gfx::draw_player_shadow)
