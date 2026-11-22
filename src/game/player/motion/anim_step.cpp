// The per-player animation step run every frame by the animation state machine.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kHomePoint = 0x0C0CA338;         // sub_0c0ca338(team, &x, &z): the team's reference point
constexpr uint32_t kActionCode = 0x0C113202;        // player_mode_allowed_bits(code): non-zero when the match code holds
constexpr uint32_t kPhaseGlobal = 0x0C25B77C;       // word: tested for non-zero before the reference-point check

}  // namespace

// Remembers the player's field position (+1136/+1144) in its team record (+512/+516) and sets bit 7 of the team
// word +480 when the player is out of the usual play area: beyond 53.5 x 34.5 units around the origin, or beyond
// 50.5 x 32.5 in the clock record's phase 16 while its counter +32 is below 120. Outside the match phases 10 and 2,
// when that global word is non-zero, the state slot is -2 and the clock record has no pending word (+84) and the match
// code
// 1 (or the clock's +8 being 1 or 12) holds, the player is instead compared with the team's reference point and only
// recorded when it is closer than one unit to it.
void player_step_anim(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerTeamRecord = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kCtxState = 8, kStateSlot = 176, kCtxClock = 52;
    constexpr uint32_t kClockPhase = 16, kClockCode = 8, kClockPending = 84, kClockCounter = 32;
    constexpr uint32_t kTeamSavedX = 512, kTeamSavedZ = 516, kTeamFlags = 480;
    constexpr int16_t kPhaseTen = 10, kPhaseTwo = 2, kPhaseSixteen = 16;
    constexpr int32_t kCounterLimit = 120, kNoSlot = -2;
    constexpr uint32_t kFlagOutside = 128;
    constexpr uint32_t kFrameBytes = 20;  // two saved registers, the return address and two local floats
    const float kTiny = float_from_bits(0x33D6BF94);
    const float kWideX = 53.5f, kWideZ = 34.5f, kNarrowX = 50.5f, kNarrowZ = 32.5f, kUnit = 1.0f;
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    const int16_t phase = load<int16_t>(clock + kClockPhase);
    if (phase == kPhaseTen || phase == kPhaseTwo) return;

    const auto record_position = [&] {
        store<float>(team + kTeamSavedX, load<float>(player + kPlayerX));
        store<float>(team + kTeamSavedZ, load<float>(player + kPlayerZ));
        store<uint32_t>(team + kTeamFlags, load<uint32_t>(team + kTeamFlags) | kFlagOutside);
    };

    bool near_reference = false;
    if (load<uint32_t>(kPhaseGlobal) != 0 &&
        load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateSlot) == kNoSlot &&
        load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + kClockPending) == 0) {
        const uint32_t current = load<uint32_t>(context.address + kCtxClock);
        bool code_ok = false;
        if (load<int16_t>(current + kClockCode) != 0) {
            code_ok = call_game<int32_t>(kActionCode, 1u) != 0;
        }
        if (!code_ok) {
            const int16_t code = load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockCode);
            code_ok = code == 1 || (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockCode) == 12);
        }
        if (code_ok) near_reference = true;
    }

    if (near_reference) {
        call_game<void>(kHomePoint, team, frame[0], frame[4]);
        const float dx = load<float>(player + kPlayerX) - load<float>(frame[0]);
        const float dz = load<float>(player + kPlayerZ) - load<float>(frame[4]);
        const float squared = dx * dx + dz * dz;
        const float distance = kTiny > squared ? 0.0f : std::sqrt(squared);
        if (kUnit > distance) record_position();
        return;
    }
    if (std::fabs(load<float>(player + kPlayerX)) > kWideX) return record_position();
    if (std::fabs(load<float>(player + kPlayerZ)) > kWideZ) return record_position();
    const uint32_t record = load<uint32_t>(context.address + kCtxClock);
    if (load<int16_t>(record + kClockPhase) != kPhaseSixteen) return;
    if (load<int32_t>(record + kClockCounter) >= kCounterLimit) return;
    if (std::fabs(load<float>(player + kPlayerX)) > kNarrowX) return record_position();
    if (std::fabs(load<float>(player + kPlayerZ)) > kNarrowZ) return record_position();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BB42C, player_step_anim, game::player::player_step_anim)
