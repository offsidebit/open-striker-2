// Action-submit handlers that set a player's target (player_action_submit_dispatch and
// player_act_submit_vel_dispatch run them by action and return their result, 7).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;   // player_set_target_pos(ai, kind, word, x, z)
constexpr uint32_t kAnimStep = 0x0C0CA338;       // player_anim_step_helper(ai, out x, out z)
constexpr uint32_t kMarkDefault = 0x0C0E3894;    // player_ai_mark_default_on_cycle(player, period, phase)
constexpr uint32_t kTurnHeading = 0x0C0E3622;    // ai_turn_heading(player, mode) -> heading
constexpr uint32_t kMoveTo = 0x0C0C86E4;         // player_move_to(ai, kind, heading, flag, x, z)

constexpr uint32_t kDefaultPoints = 0x0C2C0350;  // 20-byte entries: x +12, z +16
constexpr uint32_t kPlayerTeam = 14;             // s8
constexpr uint32_t kPlayerSlot = 13;             // s8
constexpr uint32_t kPlayerWord44 = 44;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kTeamFirst = 4;               // word: first player number
constexpr uint32_t kTeamWord92 = 92;
constexpr uint32_t kCtxClockRecord = 52;
constexpr uint32_t kClockPhase = 16, kClockMode = 20, kClockElapsed = 32;  // s16, s16, word

constexpr int32_t kSubmitted = 7;

}  // namespace

// player_move_to_default_cycle @0C0DF09E: marks the default cycle (90, 30), turns the heading and moves the AI to the
// default point of slot `slot` (table 0C2C0350).
int32_t move_to_default_cycle(uint32_t player, uint32_t slot, ContextPointer context) {
    // r13, fr14, fr15, pr and one local (the AI record).
    const GuestFrame frame(20);
    store<uint32_t>(frame[0], load<uint32_t>(player + Player::kTeamPointer));
    const uint32_t point = kDefaultPoints + 20 * (slot & 0xFF);
    const float x = load<float>(point + 12), z = load<float>(point + 16);
    call_game(kMarkDefault, player, 90, 30, context);
    const uint32_t heading = call_game<uint32_t>(kTurnHeading, player, 0, context);
    call_game(kMoveTo, load<uint32_t>(frame[0]), 4, heading, 1, x, z, context);
    return kSubmitted;
}

// player_set_target_pos_checked @0C0DC680: in clock phase 9, targets (kind 3, the player's word +44) its own
// position once the clock (mode 5) is past 60 - 3 * slot (slot - 5 below 6), else the team's first player's.
int32_t set_target_pos_checked(uint32_t player, ContextPointer context) {
    const GuestFrame frame(8);  // r13 and pr
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t first = ctx.player(load<int32_t>(team + kTeamFirst));
    if (load<int16_t>(context_word(context, kCtxClockRecord) + kClockPhase) != 9) return kSubmitted;
    const int32_t slot = load<int8_t>(player + kPlayerSlot);
    int32_t limit = slot >= 6 ? -(slot * 3) : -((load<int8_t>(player + kPlayerSlot) - 5) * 3);
    limit += 60;
    const uint32_t clock = context_word(context, kCtxClockRecord);
    const uint32_t source =
        load<int16_t>(clock + kClockMode) == 5 && load<int32_t>(clock + kClockElapsed) > limit ? player : first;
    const float x = load<float>(source + kPlayerX), z = load<float>(source + kPlayerZ);
    call_game(kSetTargetPos, ai, 3, load<uint32_t>(player + kPlayerWord44), x, z);
    return kSubmitted;
}

// player_set_target_pos_nudge @0C0DC3E4: targets (kind 1, the team's word +92) the point the animation step helper
// gives for the player's AI.
int32_t set_target_from_anim_step(uint32_t player, ContextPointer context) {
    // r13, pr and 12 bytes of locals: the point (x, z) and the team record.
    const GuestFrame frame(20);
    const MatchContext ctx(context);
    store<uint32_t>(frame[8], ctx.team(load<int8_t>(player + kPlayerTeam)));
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    call_game(kAnimStep, ai, frame[0], frame[4], context);
    const uint32_t word = load<uint32_t>(load<uint32_t>(frame[8]) + kTeamWord92);
    call_game(kSetTargetPos, ai, 1, word, load<float>(frame[0]), load<float>(frame[4]));
    return kSubmitted;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DF09E, player_move_to_default_cycle, game::player::move_to_default_cycle)
VS2_GAME_FUNCTION(0x0C0DC680, player_set_target_pos_checked, game::player::set_target_pos_checked)
VS2_GAME_FUNCTION(0x0C0DC3E4, player_set_target_pos_nudge, game::player::set_target_from_anim_step)
