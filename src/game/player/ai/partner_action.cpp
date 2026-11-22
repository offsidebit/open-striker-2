// A paired action with the partner: the player the team (by the player's byte +15) names in its word +776. While
// the AI record's current action has code 4, 5, 10 or 11 and the match record's words +188 and +196 are -2, the
// player may start one of two preset actions (0C12BAE6 / 0C12BAE8) with the partner when the partner is the match
// record's player, runs action 42, faces within 4095 of the player's heading and stands in a small box in front of
// it (lateral offset at most 0.9, forward offset at most 0.5, bearing within 18204 either way). The bearing's side
// and the blend comparison decide which preset, and whether any. On success both player numbers are recorded in the
// match record (+196, +200) and 1 is returned, else 0.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTargetInWindow = 0x0C0686F4;    // ai_target_in_window(record, player)
constexpr uint32_t kBlendCompare = 0x0C067C40;      // match_blend_and_compare_slots(record, player) -> u8
constexpr uint32_t kActionTiming = 0x0C0ED754;      // snd_object_update(record): value handed to the apply step
constexpr uint32_t kApplyAction =
    0x0C061078;       // ai_pipeline_apply_action(record, player, value, action) + four pushed words
constexpr uint32_t kReleaseModeFlag = 0x0C0702D4;   // ai_release_mode_flag(player, mode)

constexpr uint32_t kPresetPlain = 0x0C12BAE6;       // action word used when the blend comparison fails
constexpr uint32_t kPresetBlended = 0x0C12BAE8;     // action word used when it holds

// Match context (r14).
constexpr uint32_t kContextAngle = 0;     // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextMatch = 8;     // word: match record
constexpr uint32_t kContextTeams = 76;    // words: team records by side
constexpr uint32_t kContextPlayers = 196; // words: player records by number
constexpr uint32_t kMatchPlayer = 60;     // word: a player number the partner must have
constexpr uint32_t kMatchWord188 = 188;   // word: must be -2
constexpr uint32_t kMatchWord196 = 196;   // word: must be -2; receives the player's number on success
constexpr uint32_t kMatchWord200 = 200;   // word: receives the partner's number on success
constexpr int32_t kNone = -2;

// AI record.
constexpr uint32_t kRecordDescriptor = 0;   // word: current action descriptor; its first word is the code
constexpr uint32_t kRecordLinked = 4;       // word: linked descriptor; its byte +19 blocks the action
constexpr uint32_t kRecordLinkedFlag = 208; // byte
constexpr uint32_t kLinkedBlock = 19;

// Player records.
constexpr uint32_t kPlayerNumber = 12;      // signed byte
constexpr uint32_t kPlayerTeamSide = 15;    // signed byte: index into the context's team records
constexpr uint32_t kPlayerFlags = 24;       // word: bit 10 blocks the partner
constexpr uint32_t kPlayerHeading = 44;     // word: heading, low 16 bits
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerTeam = 0xD00;     // word: team record
constexpr uint32_t kTeamPartner = 776;      // word: number of the team's partner player
constexpr uint32_t kTeamAiRecord = 628;     // the AI record inside the team record: its first word is the current
                                            // descriptor, whose first word is the action code

constexpr int32_t kRequiredAction = 42;
constexpr uint32_t kMaxHeadingGap = 4095, kMaxBearing = 18204;
constexpr float kMaxLateral = 0x1.CCCCCCp-1f;   // game value 0.899999976
constexpr float kMaxForward = 1.5f;             // compared with the forward offset plus 1
constexpr float kTinyLengthSquared = 0x1.AD7F28p-24f;  // game value 9.99999941e-08
constexpr float kNegativeZero = -0.0f;          // the original adds it to both coordinates

bool is_paired_action_code(uint32_t code) { return code == 4 || code == 5 || code == 10 || code == 11; }

uint32_t magnitude_u16(int32_t value) { return static_cast<uint32_t>(value >= 0 ? value : -value) & 0xFFFF; }

}  // namespace

// ai_try_partner_action
int32_t try_partner_action(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kOffsetSide = 0, kBlendResult = 4, kSine = 8, kCosine = 12, kAction = 16;
    constexpr uint32_t kOffset = 20;   // three floats: dx, dz and -1
    constexpr uint8_t kSidePositive = 1, kSideNegative = 2;
    const uint32_t ctx = context.address;
    GuestFrame frame(68);  // six saved registers, a saved float, return address and 36 bytes of locals

    if (!is_paired_action_code(load<uint32_t>(load<uint32_t>(record + kRecordDescriptor)))) return 0;
    const uint32_t match = load<uint32_t>(ctx + kContextMatch);
    if (load<int32_t>(match + kMatchWord188) != kNone) return 0;
    if (load<int32_t>(match + kMatchWord196) != kNone) return 0;
    if (load<uint8_t>(record + kRecordLinkedFlag) == 1 &&
        load<int8_t>(load<uint32_t>(record + kRecordLinked) + kLinkedBlock) != 0) {
        return 0;
    }
    if (call_game<int32_t>(kTargetInWindow, record, player) == 0) return 0;

    const int32_t teamSide = load<int8_t>(player + kPlayerTeamSide);
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSide));
    const uint32_t partnerNumber = load<uint32_t>(team + kTeamPartner);
    const uint32_t partner = load<uint32_t>(ctx + kContextPlayers + 4 * partnerNumber);
    const uint32_t matchPlayer = load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPlayer);
    const uint32_t partnerTeam = load<uint32_t>(partner + kPlayerTeam);
    if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(partner + kPlayerNumber))) != matchPlayer) return 0;
    if (load<int32_t>(load<uint32_t>(partnerTeam + kTeamAiRecord)) != kRequiredAction) return 0;
    if (((load<uint32_t>(partner + kPlayerFlags) >> 10) & 1) == 1) return 0;
    const int32_t headingGap =
        static_cast<int16_t>(load<uint32_t>(partner + kPlayerHeading) - load<uint32_t>(player + kPlayerHeading));
    if (magnitude_u16(headingGap) > kMaxHeadingGap) return 0;

    // The offset to the partner, kept as (dx, dz, -1).
    const float dz = load<float>(partner + kPlayerZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(partner + kPlayerX) - load<float>(player + kPlayerX);
    store<float>(frame[kOffset], dx);
    store<float>(frame[kOffset + 4], dz);
    store<float>(frame[kOffset + 8], -1.0f);

    // The original tests the third component (always -1) before using the direction and again before the length;
    // the arms for a non-negative value are kept.
    const uint32_t heading = load<uint32_t>(player + kPlayerHeading);
    uint32_t direction;
    {
        const PushedWords pushed{heading};
        if (0.0f > load<float>(frame[kOffset + 8])) {
            const float x = load<float>(frame[kOffset]) + kNegativeZero;
            const float z = load<float>(frame[kOffset + 4]) + kNegativeZero;
            const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
            direction = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angleFunction, x, z)));
        } else {
            direction = load<uint32_t>(frame[kOffset + 12]);
        }
    }
    const int32_t bearing = static_cast<int16_t>(heading - direction);
    float length = load<float>(frame[kOffset + 8]);
    if (0.0f > length) {
        length = 0.0f;
        const float ox = load<float>(frame[kOffset]), oz = load<float>(frame[kOffset + 4]);
        if (!(kTinyLengthSquared > ox * ox + oz * oz)) length = std::sqrt(ox * ox + oz * oz);
    }
    const math::SineCosine unit = math::fsca_sin_cos(static_cast<uint32_t>(bearing) & 0xFFFF);
    store<float>(frame[kSine], unit.sin);
    store<float>(frame[kCosine], unit.cos);
    store<float>(frame[kSine], load<float>(frame[kSine]) * length);
    store<float>(frame[kCosine], load<float>(frame[kCosine]) * length);
    const float lateral = std::fabs(load<float>(frame[kSine]));
    // The original leaves this value in the first float argument register, where the apply step's callees find it.
    g_cpu.fr.f[4] = lateral;
    if (lateral > kMaxLateral) return 0;
    if (load<float>(frame[kCosine]) + 1.0f > kMaxForward) return 0;
    if (magnitude_u16(bearing) > kMaxBearing) return 0;

    const uint8_t side = bearing >= 0 ? kSidePositive : kSideNegative;
    store<uint8_t>(frame[kOffsetSide], side);
    const uint32_t blended = call_game<uint8_t>(kBlendCompare, record, player);
    store<uint32_t>(frame[kBlendResult], blended);
    const auto side_is = [&](uint8_t wanted) { return load<uint8_t>(frame[kOffsetSide]) == wanted; };
    const bool proceed = (blended == 1 && side_is(kSideNegative)) ||
                         (load<uint32_t>(frame[kBlendResult]) == 0 && side_is(kSidePositive));
    if (!proceed) return 0;

    const uint32_t timing = call_game<uint32_t>(kActionTiming, record, player);
    store<uint32_t>(frame[kOffsetSide], load<uint32_t>(player + kPlayerHeading));  // the heading, restored on failure
    copy_action_word(frame[kAction], load<uint32_t>(frame[kBlendResult]) == 0 ? kPresetPlain : kPresetBlended);
    store<uint32_t>(player + kPlayerHeading, load<uint32_t>(partner + kPlayerHeading) & 0xFFFF);
    uint32_t applied;
    {
        const PushedWords pushed{1u, 0u, 0u, 1u};
        applied = call_game<uint8_t>(kApplyAction, record, player, timing, frame[kAction]);
    }
    if (applied > 1) {
        store<uint32_t>(player + kPlayerHeading, load<uint32_t>(frame[kOffsetSide]) & 0xFFFF);
        return 0;
    }
    call_game<void>(kReleaseModeFlag, player, 1);
    store<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchWord196,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber))));
    store<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchWord200,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(partner + kPlayerNumber))));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05F8CC, ai_try_partner_action, game::player::try_partner_action)
