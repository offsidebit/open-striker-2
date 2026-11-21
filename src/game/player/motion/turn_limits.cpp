// Turn limits of a player's animation: how far (in 16-bit angle units, 65536 = a full turn) the player may turn to
// either side while playing an animation, chosen from the animation's code and kind, and the clamp that applies them.
// Animations of kind 12 played on side 0, and of kind 16 played on side 1, have their limits mirrored.
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Angles, in 16-bit angle units (each is the game's rounding of the angle in degrees).
constexpr uint32_t kDeg5 = 910, kDeg10 = 1820, kDeg15 = 2730, kDeg20 = 3640, kDeg25 = 4550, kDeg30 = 5460;
constexpr uint32_t kDeg35 = 6370, kDeg45 = 8191, kDeg50 = 9101, kDeg55 = 10011, kDeg60 = 10922;
constexpr int32_t kMinusDeg90 = -16383;

// Animation descriptor (the context's table at +0x38, indexed by the animation id).
constexpr uint32_t kAnimCode = 0;      // word: which animation this is
constexpr uint32_t kAnimKind = 100;    // word
constexpr uint32_t kAnimPitch = 136;   // word: an angle; above -90 degrees the turn limits are wider
constexpr uint32_t kKindTurnable = 2;  // kind whose limits depend only on the code and kAnimPitch
constexpr uint32_t kKindMirroredOnSide0 = 12, kKindMirroredOnSide1 = 16;

// Player record fields.
constexpr uint32_t kAnimId = 0x44;      // s16
constexpr uint32_t kTeamIndex = 0x0E;   // s8: index into MatchContext::team
constexpr uint32_t kPositionZ = 0x478;  // float

// Team record bytes telling, for the half of the pitch the player is in (z above 0, or not), whether wide turns are
// allowed there (compared with 0 or 1 depending on the mirroring).
constexpr uint32_t kTeamPositiveHalf = 58, kTeamOtherHalf = 59;
// World record byte that enables the wide turns at all.
constexpr uint32_t kWorldWideTurns = 14680;

bool limits_mirrored(uint32_t anim, uint32_t side) {
    if (side == 0 && load<uint32_t>(anim + kAnimKind) == kKindMirroredOnSide0) return true;
    return side == 1 && load<uint32_t>(anim + kAnimKind) == kKindMirroredOnSide1;
}

bool code_in(uint32_t code, std::initializer_list<uint32_t> codes) {
    for (const uint32_t candidate : codes) {
        if (code == candidate) return true;
    }
    return false;
}

// The game's clamp: the bounds are taken in the order given, and when `low` is above `high` the tests run the other
// way round (the value then ends up between `high` and `low`).
int32_t clamp_between(int32_t value, int32_t low, int32_t high) {
    if (low > high) {
        if (high > value) return high;
        if (low >= value) return value;
        return low;
    }
    if (low > value) return low;
    if (high >= value) return value;
    return high;
}

int32_t negate(int32_t value) { return static_cast<int32_t>(0u - static_cast<uint32_t>(value)); }

}  // namespace

// Writes the turn limits of animation `anim` for the player: the limit to one side to *lowOut, to the other to
// *highOut. The fifth argument (a stack word) is the side the animation is played on, the sixth a flag that selects
// the variant of some codes (1 = the alternative limits). The default for unlisted codes is 45/10 degrees, widened to
// 45/60 when the flag is set, the world allows wide turns and the team's byte for the player's half of the pitch says
// so.
void player_turn_limits(uint32_t player, uint32_t anim, uint32_t lowOut, uint32_t highOut, ContextPointer context) {
    const uint32_t side = stack_argument<uint32_t>(0);
    const uint32_t variant = stack_argument<uint32_t>(1);
    const MatchContext ctx(context);
    const auto set = [lowOut, highOut](uint32_t low, uint32_t high) {
        store<uint32_t>(lowOut, low);
        store<uint32_t>(highOut, high);
    };
    const uint32_t code = load<uint32_t>(anim + kAnimCode);

    if (load<uint32_t>(anim + kAnimKind) == kKindTurnable) {
        if (code_in(code, {261, 262})) return set(kDeg55, kDeg35);
        if (code == 263) return set(kDeg55, kDeg50);
        if (static_cast<int32_t>(load<uint32_t>(anim + kAnimPitch)) > kMinusDeg90) return set(kDeg45, kDeg20);
        return set(kDeg20, kDeg10);
    }

    if (code_in(code, {159, 286, 287, 276, 277})) return set(variant == 1 ? kDeg45 : kDeg15, kDeg10);
    if (code_in(code, {882, 883, 884, 268, 269, 270})) return set(kDeg25, kDeg10);
    if (code_in(code, {897, 898, 899})) return variant == 1 ? set(kDeg15, kDeg10) : set(kDeg15, kDeg5);
    if (code_in(code, {282, 283, 284})) return set(variant == 1 ? kDeg30 : kDeg15, kDeg10);
    if (code_in(code, {265, 266, 267, 285, 281})) return set(kDeg15, kDeg10);
    if (code_in(code, {901, 902, 903, 275})) return set(kDeg45, kDeg60);

    set(kDeg45, kDeg10);
    // The kind is read again here: the limits just written could, in principle, have landed in the descriptor.
    const bool mirrored = limits_mirrored(anim, side);
    if (variant != 1) return;
    if (load<int8_t>(ctx.world() + kWorldWideTurns) != 1) return;
    const uint32_t team = ctx.team(load<int8_t>(player + kTeamIndex));
    const uint32_t halfByte = load<float>(player + kPositionZ) > 0.0f ? kTeamPositiveHalf : kTeamOtherHalf;
    const int8_t allowed = load<int8_t>(team + halfByte);
    if (allowed != (mirrored ? 0 : 1)) return;
    set(kDeg45, kDeg60);
}

// Clamps the 16-bit angle `value` of the record to its animation's turn limits: to [-low, high], or to [-high, low]
// when the animation is mirrored for `side` (the fifth argument, a stack word). Returns the clamped value.
int32_t player_clamp_turn(uint32_t record, uint32_t value, int32_t low, int32_t high, ContextPointer context) {
    const uint32_t side = stack_argument<uint32_t>(0);
    const int32_t id = load<int16_t>(record + kAnimId);
    const uint32_t anim = load<uint32_t>(context_word(context, kCtxObjects) + 4 * static_cast<uint32_t>(id));
    const int32_t angle = static_cast<int16_t>(value);
    if (limits_mirrored(anim, side)) return clamp_between(angle, negate(high), low);
    return clamp_between(angle, negate(low), high);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F7E9A, player_turn_limits, game::player::player_turn_limits)
VS2_GAME_FUNCTION(0x0C0F8110, player_clamp_turn, game::player::player_clamp_turn)
