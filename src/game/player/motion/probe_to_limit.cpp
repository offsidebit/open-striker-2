// Moving a player along an animation toward a point, with a probe run of the animation (player_probe_advance) to
// measure where the animation alone would take him.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::player {
namespace {

// ±|value| kept to 16 bits the way the original takes it apart: the magnitude cut to an unsigned halfword, the
// sign put back.
int32_t signed_halfword_magnitude(uint32_t value) {
    if (static_cast<int32_t>(value) >= 0) return static_cast<int32_t>(value & 0xFFFF);
    return -static_cast<int32_t>((0u - value) & 0xFFFF);
}

}  // namespace

// player_probe_advance_to_anim_limit(probe, player, heading, limit, x, z): `probe` is a probe record (its word +0
// points to its settings: +84 a heading offset, +96 the default frame limit, +124 the frame cap). From the player's
// animation frame (+1184) to `limit` (at most the default limit), the player's animation is probed - to frame 120
// when the team's chosen action code (byte +204 of the context's +28 record) is 31, else to a frame chosen by the
// animation id (+68): 31 for 575, 60 for 627, 635 and 567, 23 for 577, 30 for 610, the default limit otherwise.
// The player then moves toward (x, z) from where the probe ended (the context's probe record, word +296) by one
// frame's share of the way over the frames to go, scaled by his speed +1192 (0.1 when it is zero).
//
// The remaining frames (`limit` capped at +124, minus the start frame, plus one) are counted in units of that
// speed (ratio_round_up); when there is at least one, the probe gets the heading change it has to make - `heading`
// against the player's heading +44 plus the offset (negated when bit 1 of the player's flags +24 is set) - at
// +172, and that change and the change plus the offset, each divided by the count, at +176 and +16. When the start
// frame is already past the limit, or no unit remains, the three words are cleared.
void probe_advance_to_anim_limit(uint32_t probe, uint32_t player, uint32_t heading, float limit, float x, float z,
                                 ContextPointer context) {
    constexpr uint32_t kProbeAdvance = 0x0C0DA91A;   // player_probe_advance(player, end frame)
    constexpr uint32_t kRatioRoundUp = 0x0C109E6A;   // ratio_round_up(a, b) -> whole units
    constexpr uint32_t kCtxActionRecord = 28, kCtxProbe = 296;
    constexpr uint32_t kActionCode = 204;            // u8 of the context's +28 record (team_choose_action_code)
    constexpr uint32_t kSettingsHeadingOffset = 84, kSettingsLimit = 96, kSettingsCap = 124;
    constexpr uint32_t kProbeTurnStep = 16, kProbeTurn = 172, kProbeTurnPerUnit = 176;
    constexpr uint32_t kPlayerFlags = 24, kPlayerHeading = 44, kPlayerAnimId = 68;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerFrame = 1184, kPlayerSpeed = 1192;
    constexpr uint32_t kTurnsBack = 1u << 1;
    constexpr uint8_t kLongCode = 31;
    constexpr float kLongLimit = 120.0f;
    constexpr float kStillSpeed = 0x1.999998p-4f;   // 0.1 as the game stores it (0x3DCCCCCC)
    // Four saved registers, four saved floats, pr and 12 bytes of locals (x, z and the heading).
    constexpr uint32_t kFrameBytes = 48;
    math::require_single_moves("player_probe_advance_to_anim_limit entered with FPSCR.SZ=1");

    const GuestFrame frame(kFrameBytes);
    const auto settings = [probe] { return load<uint32_t>(probe); };
    const float startFrame = load<float>(player + kPlayerFrame);
    const float speed = load<float>(player + kPlayerSpeed);
    const float step = speed == 0.0f ? kStillSpeed : speed;
    const int32_t animId = load<int16_t>(player + kPlayerAnimId);
    if (limit > load<float>(settings() + kSettingsLimit)) limit = load<float>(settings() + kSettingsLimit);

    bool turn = false;
    float units = 0.0f;
    if (!(startFrame > limit)) {
        const uint32_t probeRecord = load<uint32_t>(context.address + kCtxProbe);
        const uint8_t code = load<uint8_t>(load<uint32_t>(context.address + kCtxActionRecord) + kActionCode);
        const float frames = (limit - startFrame) + 1.0f;
        float endFrame;
        if (code == kLongCode) {
            endFrame = kLongLimit;
        } else if (load<int16_t>(player + kPlayerAnimId) == 575) {
            endFrame = 31.0f;
        } else if (animId == 627 || animId == 635) {
            endFrame = 60.0f;
        } else if (animId == 577) {
            endFrame = 23.0f;
        } else if (animId == 567) {
            endFrame = 60.0f;
        } else if (animId == 610) {
            endFrame = 30.0f;
        } else {
            endFrame = load<float>(settings() + kSettingsLimit);
        }
        call_game(kProbeAdvance, player, endFrame);

        const float probeX = load<float>(probeRecord + kPlayerX), probeZ = load<float>(probeRecord + kPlayerZ);
        store<float>(player + kPlayerX, load<float>(player + kPlayerX) + (x - probeX) / frames * step);
        store<float>(player + kPlayerZ, load<float>(player + kPlayerZ) + (z - probeZ) / frames * step);

        if (limit > load<float>(settings() + kSettingsCap)) limit = load<float>(settings() + kSettingsCap);
        const int32_t count = call_game<int32_t>(kRatioRoundUp, (limit - startFrame) + 1.0f, step);
        g_cpu.fpul = static_cast<uint32_t>(count);
        units = static_cast<float>(count);
        turn = units > 0.0f;
    }
    if (!turn) {
        store<uint32_t>(probe + kProbeTurnStep, 0);
        store<uint32_t>(probe + kProbeTurnPerUnit, 0);
        store<uint32_t>(probe + kProbeTurn, 0);
        return;
    }

    const uint32_t current = load<uint32_t>(player + kPlayerHeading);
    const uint32_t offset = (load<uint32_t>(player + kPlayerFlags) & kTurnsBack) != 0
                                ? 0u - load<uint32_t>(settings() + kSettingsHeadingOffset)
                                : load<uint32_t>(settings() + kSettingsHeadingOffset);
    const int16_t change = static_cast<int16_t>(static_cast<int16_t>(heading) - (current + offset));
    store<int32_t>(probe + kProbeTurn, change);
    g_cpu.fpul = op_ftrc(static_cast<float>(signed_halfword_magnitude(load<uint32_t>(probe + kProbeTurn))) / units);
    store<uint32_t>(probe + kProbeTurnPerUnit, g_cpu.fpul);
    const uint32_t withOffset = offset + load<uint32_t>(probe + kProbeTurn);
    g_cpu.fpul = op_ftrc(static_cast<float>(signed_halfword_magnitude(withOffset)) / units);
    store<uint32_t>(probe + kProbeTurnStep, g_cpu.fpul);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C068308, player_probe_advance_to_anim_limit, game::player::probe_advance_to_anim_limit)
