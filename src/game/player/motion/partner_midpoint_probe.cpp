// Probe of a player's animation toward a point between the player and its partner.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

// player_probe_advance_to_anim_limit(record, player, heading, fr4 limit, fr5 x, fr6 z); reads XMTRX
constexpr uint32_t kProbeAdvanceToAnimLimit = 0x0C068308;

// Fields of the match context (r14).
constexpr uint32_t kContextAngleRoutine = 0;   // word: math_atan2_fixed(fr4, fr5) -> 16-bit angle
constexpr uint32_t kContextTeamFlags = 40;     // word: bytes indexed from +16 by a player's team byte
constexpr uint32_t kContextPlayers = 196;      // words: player records

// Fields of the player record.
constexpr uint32_t kPlayerTeam = 12;           // s8
constexpr uint32_t kPlayerAction = 68;         // s16: action code
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAnimLimit = 1188;    // float
constexpr uint32_t kPlayerRecord = 3328;       // word: record with the partner index at +500 (-2 = none)
constexpr uint32_t kRecordPartner = 500;
constexpr uint32_t kRecordProbe = 628;
constexpr uint32_t kFlagsStart = 16;

constexpr int32_t kNoPartner = -2;
constexpr int32_t kActionA = 549, kActionB = 610;
constexpr float kHalf = 0.5f;
// Offsets of the probe point along the direction to the partner (sin/cos weights) for the two actions.
constexpr float kForwardA = -0x1.999998p-1f;   // game value -0.79999995 (0xBF4CCCCC)
constexpr float kSideA = -0x1.810624p-4f;      // game value -0.094 (0xBDC08312)
constexpr float kForwardB = -0x1.947aep-2f;    // game value -0.39499998 (0xBECA3D70)
constexpr float kSideB = -0x1.78d4fcp-4f;      // game value -0.09199999 (0xBDBC6A7E)

}  // namespace

// player_probe_to_partner_midpoint @0C0BC008: with a partner (record word +500 is not -2) marks the player's team flag byte, takes the
// midpoint between the player and its partner and shifts it by (forward, side) = (-0.8, -0.094) for action 549,
// (-0.395, -0.092) for action 610 and nothing otherwise, rotated into the direction from the player to the partner,
// then advances the player's animation probe to that point. Nothing happens without a partner.
void player_probe_to_partner_midpoint(uint32_t player, ContextPointer context) {
    SavedCalleeSavedFloats saved_floats;  // the original keeps fr12..fr15 as locals and restores them on return
    GuestFrame frame(56);                 // 2 registers, 4 floats, pr and 28 bytes of locals
    const uint32_t record = load<uint32_t>(player + kPlayerRecord);
    store<uint32_t>(frame[8], static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerAction))));
    if (static_cast<int32_t>(load<uint32_t>(record + kRecordPartner)) == kNoPartner) return;

    const uint32_t partner_index = load<uint32_t>(record + kRecordPartner);
    const uint32_t partner = load<uint32_t>(context.address + kContextPlayers + 4 * partner_index);
    const float own_x = load<float>(player + kPlayerX);
    store<float>(frame[24], own_x);
    const float partner_x = load<float>(partner + kPlayerX);
    store<float>(frame[20], partner_x);
    float mid_x = (own_x + partner_x) * kHalf;
    const float own_z = load<float>(player + kPlayerZ);
    store<float>(frame[16], own_z);
    const float partner_z = load<float>(partner + kPlayerZ);
    store<float>(frame[12], partner_z);
    float mid_z = (own_z + partner_z) * kHalf;

    const uint32_t angle_routine = load<uint32_t>(context.address + kContextAngleRoutine);
    const int32_t heading = static_cast<int16_t>(call_game<int32_t>(
        angle_routine, load<float>(frame[20]) - load<float>(frame[24]), partner_z - load<float>(frame[16])));
    const uint32_t team_flags = load<uint32_t>(context.address + kContextTeamFlags);
    const int32_t team = load<int8_t>(player + kPlayerTeam);
    store<uint8_t>(team_flags + kFlagsStart + static_cast<uint32_t>(team), 1);

    float forward = 0.0f, side = 0.0f;
    const int32_t action = static_cast<int32_t>(load<uint32_t>(frame[8]));
    if (action == kActionA) {
        forward = kForwardA;
        side = kSideA;
    } else if (action == kActionB) {
        forward = kForwardB;
        side = kSideB;
    }
    const uint32_t angle = static_cast<uint32_t>(heading) & 0xFFFF;
    store<uint32_t>(frame[8], angle);
    const math::SineCosine first = math::fsca_sin_cos(angle);
    store<float>(frame[0], first.sin);
    store<float>(frame[4], first.cos);
    store<float>(frame[0], load<float>(frame[0]) * forward);
    store<float>(frame[4], load<float>(frame[4]) * forward);
    const math::SineCosine second = math::fsca_sin_cos(load<uint32_t>(frame[8]));
    mid_z = mid_z + load<float>(frame[4]);
    mid_x = mid_x + load<float>(frame[0]);
    store<float>(frame[0], second.sin);
    store<float>(frame[4], second.cos);
    store<float>(frame[0], load<float>(frame[0]) * side);
    store<float>(frame[4], load<float>(frame[4]) * side);
    mid_z = mid_z + load<float>(frame[0]);
    mid_x = mid_x - load<float>(frame[4]);
    call_game<void>(kProbeAdvanceToAnimLimit, record + kRecordProbe, player,
                    static_cast<uint32_t>(heading), load<float>(player + kPlayerAnimLimit), mid_x, mid_z);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BC008, player_probe_to_partner_midpoint, game::player::player_probe_to_partner_midpoint)
