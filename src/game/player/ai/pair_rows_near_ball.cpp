// Marks the rows of a player pair record that lie close to the ball: for each pair row 0..4 (rows 1 and 2 are left
// out when the pair's byte +13 is set) takes the row's midpoint (ai_pair_midpoint) and, when it is closer to the ball
// than the row's radius plus the ball's speed term (+20 / 60), sets the row's bit in the word at +496 of `target`
// indexed by the pair's byte +12. Returns 1 when any bit was set. The context (r14) is the match context: +4 the
// state record, whose word +14488 is the ball record (x at +8, z at +16, +20 the speed).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {

using gfx::vector_unit::planar_length_squared;
namespace {

constexpr uint32_t kPairMidpoint = 0x0C07BD98;       // ai_pair_midpoint(pair, row code, &x, &z) -> 0 when unavailable

constexpr uint32_t kRowCodes = 0x0C1928D8;           // word per row: the second slot / bit position of the row
constexpr uint32_t kRowRadii = 0x0C1928C4;           // float per row: the radius around the ball for the row
constexpr uint32_t kRowCount = 5;

constexpr uint32_t kContextState = 4;
constexpr uint32_t kStateBall = 14488;
constexpr uint32_t kBallX = 8, kBallZ = 16, kBallSpeed = 20;   // floats
constexpr float kFramesPerSecond = 60.0f;

constexpr uint32_t kPairFlag = 13;                   // s8: set drops the rows 1 and 2
constexpr uint32_t kPairSlot = 12;                   // s8: which mask word of the target to mark
constexpr uint32_t kTargetMasks = 496;               // words

constexpr uint32_t kFrameBytes = 40 + 16;
constexpr uint32_t kPointX = 0, kPointZ = 4;

// shad: shifts left for a non-negative count (low five bits), right (arithmetic) for a negative one.
int32_t dynamic_shift(int32_t value, int32_t count) {
    const uint32_t amount = static_cast<uint32_t>(count) & 0x1F;
    if (count >= 0) return static_cast<int32_t>(static_cast<uint32_t>(value) << amount);
    return amount == 0 ? (value < 0 ? -1 : 0) : value >> (32 - amount);
}

}  // namespace

int32_t pair_mark_rows_near_ball(uint32_t target, uint32_t pair, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateBall);
    const float ballX = load<float>(ball + kBallX);
    const float ballZ = load<float>(ball + kBallZ);
    const float speedTerm = load<float>(ball + kBallSpeed) / kFramesPerSecond;

    int32_t marked = 0;
    for (uint32_t row = 0; row < kRowCount; ++row) {
        if (load<int8_t>(pair + kPairFlag) != 0 && (row == 1 || row == 2)) continue;
        const uint32_t code = load<uint32_t>(kRowCodes + 4 * row);
        if (call_game<int32_t>(kPairMidpoint, pair, code, frame[kPointX], frame[kPointZ]) == 0) continue;

        // Squared distance from the ball against the squared radius, summed as the original's dot product.
        const float dx = load<float>(frame[kPointX]) - ballX;
        const float dz = load<float>(frame[kPointZ]) - ballZ;
        const float distanceSquared = planar_length_squared(dx, dz);
        const float radius = load<float>(kRowRadii + 4 * row) + speedTerm;
        if (!(radius * radius > distanceSquared)) continue;

        const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pair + kPairSlot)));
        const uint32_t mask = target + kTargetMasks + 4 * slot;
        const uint32_t bit = static_cast<uint32_t>(dynamic_shift(1, static_cast<int32_t>(code)));
        store<uint32_t>(mask, load<uint32_t>(mask) | bit);
        marked = 1;
    }
    return marked;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07A92A, ai_pair_mark_rows_near_ball, game::player::pair_mark_rows_near_ball)
