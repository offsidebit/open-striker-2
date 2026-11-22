// AI intent checks: whether a player may act on another one, and the steps that follow. These read the caller's
// "current object" (r14) as a ContextPointer; its fields are named by offset only because what it is has not been
// established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = Player::kTeamPointer;
constexpr uint32_t kEnterStateFunction = refs::kEnterState;
constexpr uint32_t kPairGetFieldFunction = refs::kPairGetField;
constexpr uint32_t kActiveIntentFunction = 0x0C07061E;    // active_intent below
constexpr uint32_t kSetRateFunction = 0x0C0DAE38;         // player_set_value_4a4_clear_flag_100: stores the animation rate/end value
constexpr uint32_t kTimeOffset = 0x4A0;                   // float at +0x4A0 of a player
constexpr uint32_t kDifferenceLimit = 0x1FFF;  // limit for a 16-bit difference (nothing else known)

// Absolute value of a signed 16-bit difference, as an unsigned 16-bit quantity.
uint32_t abs16(uint32_t difference) {
    const int32_t value = static_cast<int16_t>(difference);
    return (value >= 0 ? static_cast<uint32_t>(value) : 0u - static_cast<uint32_t>(value)) & 0xFFFF;
}

}  // namespace

// Whether `player` has an active intent against `other` (the original returns 1 or 0). Rules, in order:
//   - the other's team record has a state byte (+0x18) of 8, or the player's byte +0x2C is 1: no;
//   - player byte +0x73 is 1 and the team byte +0x3C4 is 1: yes if the player's byte +0x8A is 26 or 24;
//   - then by the player's descriptor byte +0x18 (1, 2 or other) with checks on the context's records.
// The exact meaning of the individual tests has not been established.
int32_t active_intent(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr float kMargin = 3.0f;
    constexpr float kMinimum = 5.0f;
    const uint32_t team = load<uint32_t>(other + kTeamPointer);
    if (load<uint8_t>(team + 24) == 8) return 0;
    if (load<int8_t>(player + 44) == 1) return 0;
    if (load<int8_t>(player + 115) == 1 && load<uint8_t>(team + 964) == 1) {
        const uint8_t code = load<uint8_t>(player + 138);
        if (code == 26 || code == 24) return 1;
    }
    const uint32_t otherId = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 12)));
    const uint32_t world = load<uint32_t>(context.address + 4);
    switch (load<uint8_t>(load<uint32_t>(player) + 24)) {
        case 1: {
            if (load<uint32_t>(world + 14504) == otherId) return 0;
            if (load<uint8_t>(load<uint32_t>(world + 15496) + 16) == 5) return 0;
            if (load<int8_t>(player + 115) == 1) return 1;
            const float reach = load<float>(player + 328) + kMargin;
            return reach > load<float>(other + kTimeOffset) ? 0 : 1;
        }
        case 2: {
            if (load<int8_t>(player + 115) == 0) return 0;
            if (load<int8_t>(team + 208) != 0) {
                if (!(load<float>(team + 544) > kMinimum)) return 0;
            }
            const uint32_t difference = static_cast<uint32_t>(load<int16_t>(team + 540)) - load<uint32_t>(other + 44);
            return abs16(difference) < kDifferenceLimit ? 1 : 0;
        }
        default: {
            if (load<int8_t>(world + 14532) != 0 && load<uint32_t>(world + 14504) == otherId &&
                load<uint8_t>(load<uint32_t>(player) + 17) == 14) {
                const uint32_t entry = load<uint32_t>(world + 14488);
                const uint32_t difference =
                    static_cast<uint32_t>(load<int16_t>(entry + 6)) - load<uint32_t>(player + 52);
                if (abs16(difference) > kDifferenceLimit) return 1;
            }
            if (load<uint8_t>(load<uint32_t>(player) + 19) != 3) return 0;
            const uint32_t record = load<uint32_t>(context.address + 16);
            return load<uint32_t>(record + 24) == otherId ? 0 : 1;
        }
    }
}

// If the intent check passes, walks the player's list of 12-byte entries (the list pointer is at descriptor+8 and
// its count at descriptor->+0xC->+0x1C): the first entry whose signed byte (+0) lies at or below `other`'s float at
// +0x4A0 and whose limit (a signed word at +2, or special values -1 and -2 read from the descriptor) is at or above
// it is selected: the rate/end function is called with that value, +0x2B is set to 1 and the entry address is stored
// at +0x94.
void select_active_entry(uint32_t player, uint32_t other) {
    GuestFrame frame(24);  // saved r9..r13 and pr
    constexpr float kOffset = -8.0f;
    if (call_game<uint32_t>(kActiveIntentFunction, player, other) == 0) return;
    uint32_t entry = load<uint32_t>(load<uint32_t>(player) + 8);
    for (int32_t i = 0;; ++i, entry += 12) {
        const uint32_t descriptor = load<uint32_t>(player);
        if (i >= load<int32_t>(load<uint32_t>(descriptor + 12) + 28)) return;
        const int32_t limitCode = load<int16_t>(entry + 2);
        float limit;
        if (limitCode == -1) {
            limit = load<float>(load<uint32_t>(player) + 96) + kOffset;
        } else if (limitCode == -2) {
            limit = load<float>(load<uint32_t>(player) + 116);
        } else {
            limit = static_cast<float>(limitCode);
        }
        const float start = static_cast<float>(static_cast<int32_t>(load<int8_t>(entry)));
        const float now = load<float>(other + kTimeOffset);
        if (start > now) continue;
        if (now > limit) continue;
        call_game<void>(kSetRateFunction, other, load<float>(other + kTimeOffset));
        store<uint8_t>(player + 43, 1);
        store<uint32_t>(player + 148, entry);
        return;
    }
}

// Starts a state change when all conditions hold; returns 1 when it did, else 0. Conditions: the player's bytes
// +0x86 and +0x83 are not 1, the type of the entry that the other's id (+0x44) selects in the context's table is 15,
// the other's team record has a non-zero byte +0x77, and the pair-field check (key 27) passes for the partner and
// for the other. The partner is found through two context tables (+0x4C by the other's byte +0x0F, then +0xC4).
// Then sets +0x86 and enters state 84 for the partner's team record (+0x274) with the partner and the context
// table's entry for its byte +0x0C.
uint32_t start_pair_state(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(20);  // saved r11..r13 and pr, one local
    const uint32_t team = load<uint32_t>(other + kTeamPointer);
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + 56) +
                                          4 * static_cast<uint32_t>(load<int16_t>(other + 68)));
    const int32_t side = load<int8_t>(other + 15);
    const uint32_t control = load<uint32_t>(context.address + 76 + 4 * static_cast<uint32_t>(side));
    const uint32_t partnerIndex = load<uint32_t>(control + 776);
    const uint32_t partner = load<uint32_t>(context.address + 196 + 4 * partnerIndex);
    const uint32_t partnerTeam = load<uint32_t>(partner + kTeamPointer);
    if (load<int8_t>(player + 134) == 1) return 0;
    if (load<uint8_t>(entry + 17) != 15) return 0;
    if (load<int8_t>(player + 131) == 1) return 0;
    if (load<int8_t>(team + 119) == 0) return 0;
    const uint32_t table = load<uint32_t>(context.address + 40);
    const uint32_t partnerKey = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(partner + 12)));
    if (call_game<uint32_t>(kPairGetFieldFunction, table, partnerKey, 27u) == 0) return 0;
    const uint32_t otherKey = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 12)));
    if (call_game<uint32_t>(kPairGetFieldFunction, load<uint32_t>(context.address + 40), otherKey, 27u) == 0) return 0;
    store<uint8_t>(player + 134, 1);
    const uint32_t state = load<uint32_t>(load<uint32_t>(context.address + 40) + 408 +
                                          4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(partner + 12))));
    call_game<void>(kEnterStateFunction, partnerTeam + 628, partner, state, 84u);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07061E, ai_has_active_intent, game::player::active_intent)
VS2_GAME_FUNCTION(0x0C07057C, ai_select_active_entry, game::player::select_active_entry)
VS2_GAME_FUNCTION(0x0C070204, ai_start_pair_state, game::player::start_pair_state)
