// Range test of an AI action between two players: how close the other player's nearest opponent (or teammate) is
// decides whether the action is skipped, allowed, or allowed in a stronger form.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomFunction = refs::kRandomAbs;    // rand_float_abs()
constexpr uint32_t kClassifyFunction = 0x0C05D1B2;        // ai_classify_by_type(record, player): category in the low byte
constexpr uint32_t kNearestFunction = 0x0C0E1B1A;         // team_find_nearest_excl1(slot, skip, offset, x, z)

constexpr uint32_t kContextFlags = 4;     // word: record whose byte +14680 selects the nearest-player lookup
constexpr uint32_t kContextPlayers = 196;  // words: player records indexed by the lookup result

constexpr uint32_t kOtherX = 1136;
constexpr uint32_t kOtherZ = 1144;

}  // namespace

// ai_pair_range_result @0C07E10E: returns 5 (action not chosen), 0, 1, or 2 (the stronger form).
// The 100-point roll must exceed 100 - 20 * (kind + bonus + 1) where `kind` is the byte at +1 of `player` and
// `bonus` the signed byte at +46. When the context's flag is set the nearest player is searched with the slot at
// +14 of `other` and the result may be 0/1 by team state; otherwise the slot at +15 is used and the result is 2 when
// the nearest is close enough for the player's kind (3: within 5, 4 and above: within 10).
int32_t pair_range_result(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr float kRollScale = 100.0f;
    constexpr float kCoincident = 0x1.ad7f28p-24f;  // game value 9.99999994e-08: squared distances below it count as 0
    constexpr float kInRange = 15.0f;
    constexpr float kNear = 0x1.4p+2f;
    constexpr float kMid = 0x1.4p+3f;
    constexpr uint32_t kOtherTeam = Player::kTeamPointer;
    constexpr uint32_t kTeamClassify = 628;
    constexpr uint32_t kTeamMode = 176;
    constexpr uint32_t kTeamFlags = 180;
    constexpr uint32_t kOtherId = 12;
    constexpr uint32_t kOtherSlotA = 14;
    constexpr uint32_t kOtherSlotB = 15;
    constexpr uint32_t kPlayerKind = 1;
    constexpr uint32_t kPlayerBonus = 46;
    constexpr uint32_t kFlagsLookupSelect = 14680;
    constexpr int32_t kNotChosen = 5;
    constexpr int32_t kCategoryOne = 1;

    GuestFrame frame(28);  // four saved registers, saved fr15, the return address and the roll byte
    const uint32_t team = load<uint32_t>(other + kOtherTeam);
    const float random = call_game<float>(kRandomFunction);
    store<uint8_t>(frame[0], static_cast<uint8_t>(op_ftrc(random * kRollScale)));

    if ((call_game<uint32_t>(kClassifyFunction, team + kTeamClassify, other) & 0xFF) != kCategoryOne) {
        return kNotChosen;
    }
    const int32_t steps = static_cast<int32_t>(load<uint8_t>(player + kPlayerKind)) +
                          load<int8_t>(player + kPlayerBonus) + 1;
    const int32_t roll = load<uint8_t>(frame[0]);
    if (!(roll > 100 - steps * 20)) return kNotChosen;

    const bool variant_a = load<int8_t>(load<uint32_t>(context.address + kContextFlags) + kFlagsLookupSelect) == 1;
    const uint32_t slot_offset = variant_a ? kOtherSlotA : kOtherSlotB;
    const uint32_t nearest_index = call_game<uint32_t>(
        kNearestFunction, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + slot_offset))),
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + kOtherId))), 1u,
        load<float>(other + kOtherX), load<float>(other + kOtherZ));
    const uint32_t nearest = load<uint32_t>(context.address + kContextPlayers + 4 * (nearest_index & 0xFF));
    const float dx = load<float>(other + kOtherX) - load<float>(nearest + kOtherX);
    const float dz = load<float>(other + kOtherZ) - load<float>(nearest + kOtherZ);
    const float squared = dx * dx + dz * dz;
    const float distance = kCoincident > squared ? 0.0f : std::sqrt(squared);

    if (variant_a) {
        if (!(kInRange > distance)) return kNotChosen;
        if (load<int8_t>(team + kTeamMode) == 0 && (load<uint32_t>(team + kTeamFlags) & 0xC) != 0) return 0;
        if (load<int8_t>(team + kTeamMode) == 3) return 1;
        return distance > kNear ? 1 : 0;
    }
    const uint32_t kind = load<uint8_t>(player + kPlayerKind);
    if (kind == 3 && kNear > distance) return 2;
    if (static_cast<int32_t>(kind) >= 4 && kMid > distance) return 2;
    return kNotChosen;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07E10E, ai_pair_range_result, game::player::pair_range_result)
