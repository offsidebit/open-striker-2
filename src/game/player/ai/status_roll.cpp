// Random re-roll of an AI player's status code: a score is built from table entries, the match's tuning value and a
// float product of two player fields, clamped to 0..100 and compared with a 0..99 dice roll.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomFunction = refs::kRandomAbs;   // rand_float_abs()
constexpr uint32_t kAddTableScore = 0x0C07E4C8;          // ai_add_table_score(player, status, band, score address)
constexpr uint32_t kBandTable = 0x0C12C8F8;              // signed bytes: base score per (strength sum, band)

constexpr uint32_t kContextProfiles = 76;  // four words: profile records (float +64 is the strength of the player)
constexpr uint32_t kContextControl = 8;    // word: record whose word +72 is a running tuning value
constexpr uint32_t kProfileStrength = 64;
constexpr uint32_t kControlTuning = 72;

}  // namespace

// ai_roll_status @0C07DB6C: decides whether a player keeps its current status. `status_address` holds the current
// status byte; the result is that status (sign-extended) or 5, which means "none".
// The strength of the player (profile float times the +0x478 float of `other`) is binned into five bands
// (below -20.1, -9.1, 9.1, 20.1, above); the band selects a base score from kBandTable, together with the average of
// the two signed bytes at +176/+177 of the other's team record. Players with kind byte 0 or 1 lose points, a tuning
// value above 100 - 10 * kind adds some more unless bit 0x80 of the other's byte +83 is set.
int32_t roll_status(uint32_t player, uint32_t other, uint32_t status_address, ContextPointer context) {
    constexpr float kRollScale = 100.0f;
    constexpr float kBandEdge1 = 0x1.4199980p+4f;   // game value 20.0999985
    constexpr float kBandEdge2 = 0x1.2333320p+3f;   // game value 9.09999943
    constexpr uint32_t kOtherSlot = 14;
    constexpr uint32_t kOtherStrength = 1144;
    constexpr uint32_t kOtherFlags = 83;
    constexpr uint32_t kOtherTeam = Player::kTeamPointer;
    constexpr uint32_t kTeamPowerA = 176, kTeamPowerB = 177;
    constexpr uint32_t kPlayerKind = 1;
    constexpr int32_t kNone = 5;
    constexpr int32_t kScoreMax = 100;
    constexpr int32_t kKindPenaltyBase = 4;
    constexpr int32_t kBonusBase = 156;
    constexpr uint8_t kFlagNoBonus = 0x80;

    GuestFrame frame(24);  // three saved registers, the return address, then the score halfword and the roll byte
    const uint32_t score_address = frame[0];
    const uint32_t roll_address = frame[4];

    const float random = call_game<float>(kRandomFunction);
    store<uint8_t>(roll_address, static_cast<uint8_t>(op_ftrc(random * kRollScale)));

    const int32_t status = load<int8_t>(status_address);
    const uint32_t team = load<uint32_t>(other + kOtherTeam);
    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + kOtherSlot)));
    const uint32_t profile = load<uint32_t>(context.address + kContextProfiles + 4 * slot);
    const float strength = load<float>(profile + kProfileStrength) * load<float>(other + kOtherStrength);

    // Average of the two power bytes, rounded toward zero, times 5; plus 20 per status step.
    const int32_t power_sum = load<int8_t>(team + kTeamPowerA) + load<int8_t>(team + kTeamPowerB);
    const int32_t half = (power_sum + (power_sum < 0 ? 1 : 0)) >> 1;
    const uint32_t power_term = static_cast<uint32_t>(half * 5 + status * 20);

    uint32_t band;
    if (!(strength > -kBandEdge1)) {
        band = 0;
    } else if (!(strength > -kBandEdge2)) {
        band = 1;
    } else if (!(strength > kBandEdge2)) {
        band = 2;
    } else if (!(strength > kBandEdge1)) {
        band = 3;
    } else {
        band = 4;
    }

    store<int16_t>(score_address, static_cast<int16_t>(load<int8_t>(kBandTable + (power_term & 0xFF) + band)));
    call_game<void>(kAddTableScore, other, static_cast<uint32_t>(load<int8_t>(status_address)), band, score_address);

    const uint32_t kind = load<uint8_t>(player + kPlayerKind);
    if (!(kind > 1)) {
        const int32_t penalty = (kKindPenaltyBase - 2 * static_cast<int32_t>(kind)) * 8;
        store<int16_t>(score_address, static_cast<int16_t>(load<int16_t>(score_address) - penalty));
    }

    const uint32_t control = load<uint32_t>(context.address + kContextControl);
    const int32_t tuning = load<int32_t>(control + kControlTuning);
    const int32_t kind_steps = static_cast<int32_t>(kind) * 10;
    if (tuning > kScoreMax - kind_steps && (load<uint8_t>(other + kOtherFlags) & kFlagNoBonus) == 0) {
        const int32_t tuning_byte = load<int8_t>(load<uint32_t>(context.address + kContextControl) + kControlTuning);
        const int32_t bonus = ((tuning_byte + kind_steps + kBonusBase) * 2) & 0xFF;
        store<int16_t>(score_address, static_cast<int16_t>(load<int16_t>(score_address) + bonus));
    }

    const int32_t raw = load<int16_t>(score_address);
    const int32_t clamped = raw < 0 ? 0 : (raw > kScoreMax ? kScoreMax : raw);
    store<int16_t>(score_address, static_cast<int16_t>(clamped));

    const int32_t roll = load<uint8_t>(roll_address);
    if (roll >= static_cast<int32_t>(load<int16_t>(score_address))) return kNone;
    return load<int8_t>(status_address);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07DB6C, ai_roll_status, game::player::roll_status)
