// Per-frame AI actions that roll dice or switch a player's state. They read the caller's "current object" (r14) as a
// ContextPointer; its fields are named by offset only because what that record is has not been established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = Player::kTeamPointer;
constexpr uint32_t kEnterStateFunction = refs::kEnterState;
constexpr uint32_t kRandomFunction = refs::kRandomAbs;
constexpr uint32_t kSoundEffectFunction = 0x0C116052;  // snd_play_se_command_3
constexpr uint32_t kScanFunction = 0x0C05BA00;         // ai_other_player_lower_profile
constexpr uint32_t kSoundEffectCode = 150;

}  // namespace

// Rolls for a reaction of a player (flags in the other's byte +0x53: 0x80 and 0xA0 mask) and, when it fires, enters a
// state and plays a sound effect; returns 1 then, else 0. It applies only when the other player's id (+0x0C) is the
// word at +0x3C of the context's +8 record.
//   - With bit 0x80: fires when the +8 record's word +0x48 exceeds 60 + 60 * (random 0..2): state 49.
//   - Without it: needs bits 2..3 of the other's team word +0xB4, and the +8 record's float +0xD0 strictly
//     between 0.8 and 1.8, then a 1 in 20 roll: state 51 or 82 depending on a coin flip.
int32_t roll_reaction(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(24);  // saved r8, r12, r13, fr15, pr and macl
    constexpr float kTwo = 2.0f;
    constexpr float kLow = 0x1.999998p-1f;   // game value 0.79999995
    constexpr float kHigh = 0x1.cccccc0p+0f;  // game value 1.79999995
    constexpr float kRollScale = 20.0f;
    const uint8_t flags = load<uint8_t>(other + 83);
    if ((flags & 0xA0) == 0) return 0;
    const uint32_t control = load<uint32_t>(context.address + 8);
    if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 12))) != load<uint32_t>(control + 60)) return 0;
    if ((flags & 0x80) != 0) {
        const int32_t limit = load<int32_t>(load<uint32_t>(context.address + 8) + 72);
        const float random = call_game<float>(kRandomFunction);
        const uint32_t roll = op_ftrc(random * kTwo);
        const int32_t threshold = static_cast<int32_t>(roll * 60u + 60u);
        if (!(limit > threshold)) return 0;
        call_game<void>(kEnterStateFunction, player, other, load<uint32_t>(other + 40), 49u);
    } else {
        const uint32_t team = load<uint32_t>(other + kTeamPointer);
        if ((load<uint32_t>(team + 180) & 0xC) == 0) return 0;
        if (!(load<float>(load<uint32_t>(context.address + 8) + 208) > kLow)) return 0;
        if (!(kHigh > load<float>(load<uint32_t>(context.address + 8) + 208))) return 0;
        const float first = call_game<float>(kRandomFunction);
        if (op_ftrc(first * kRollScale) != 10) return 0;
        const float second = call_game<float>(kRandomFunction);
        const uint32_t code = op_ftrc(second * kTwo) == 0 ? 51u : 82u;
        call_game<void>(kEnterStateFunction, player, other, load<uint32_t>(other + 40), code);
    }
    call_game<void>(kSoundEffectFunction, kSoundEffectCode);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06FBD4, ai_roll_reaction, game::player::roll_reaction)
