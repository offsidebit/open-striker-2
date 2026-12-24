// ai_pair_scan_mark_near_ball: for every active player near the ball, the pair rows still marked in the record's
// mask word of that player (+496) are cleared and re-marked per pair key when the key's pair midpoint lies near the
// ball, near the other end of the ball's path (the object at world +14492), or near that path; a marked key also
// stores a height at +672 (the ball's +12, or the height interpolated along the path).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {
namespace {

const float kMinSquared = 0x1.ad7f28p-24f;      // 1e-7 (0x33D6BF94)
const float kMinDivisor = 0x1.12e0bep-30f;      // 1e-9 (0x3089705F)

// The guarded length of the originals: 0 below the squared length 1e-7, else the square root of dx * dx + dz * dz
// (fmac: dx * dx added to dz * dz).
float guarded_length(float dx, float dz) {
    const float squared = dx * dx + dz * dz;
    return kMinSquared > squared ? 0.0f : std::sqrt(squared);
}

// The rejection test of the path checks: `value` lies outside the span between `a` and `b` (in either order).
bool outside(float value, float a, float b) {
    if (a > value || value > b) return b > value || value > a;
    return false;
}

}  // namespace

void pair_scan_mark_near_ball(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRowBits = 0x0C1928D8;       // words per row 0..4: the row's bit in the mask
    constexpr uint32_t kRowFirstKey = 0x0C1928EC, kRowLastKey = 0x0C192900;   // words per row: key range
    constexpr uint32_t kKeyNearBall = 0x0C192958;   // floats per key: distance to the ball
    constexpr uint32_t kKeyNearPath = 0x0C19299C;   // floats per key: squared distance to the path
    constexpr uint32_t kCtxWorld = 4, kCtxPlayers = 196, kWorldBall = 14488, kWorldPathEnd = 14492;
    constexpr uint32_t kObjectX = 8, kObjectHeight = 12, kObjectZ = 16, kObjectLift = 20;
    constexpr uint32_t kPlayerFlags = 24, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kRecordFirst = 0, kRecordSecond = 4, kRecordMasks = 496, kRecordHeights = 672;
    constexpr uint32_t kCacheFirst = 760, kCacheSecond = 900;
    constexpr int32_t kPlayerCount = 22, kRowCount = 5;
    constexpr float kLiftScale = 60.0f;
    const float kReachBase = 0x1.9d3458p+0f;        // 1.61408 (0x3FCE9A2C)
    constexpr uint32_t kPlayerLoop = 0x0C07ABB6, kRowLoop = 0x0C07AC64, kKeyLoop = 0x0C07ACB2;

    const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float ballX = load<float>(ball + kObjectX);
    const float ballZ = load<float>(ball + kObjectZ);
    const float lift = load<float>(ball + kObjectLift) / kLiftScale;
    const float reach = lift + kReachBase;
    const uint32_t pathEnd = load<uint32_t>(world + kWorldPathEnd);
    const float endX = load<float>(pathEnd + kObjectX);
    const float endZ = load<float>(pathEnd + kObjectZ);
    const float spanX = ballX - endX, spanZ = ballZ - endZ;
    const float spanSquared = spanX * spanX + spanZ * spanZ;
    const auto world_now = [&] { return load<uint32_t>(context.address + kCtxWorld); };   // re-read as the original

    for (int32_t number = 0; number < kPlayerCount; ++number) {
        loop_back_edge(kPlayerLoop);
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * static_cast<uint32_t>(number));
        if (load<uint32_t>(player) == 0) continue;
        if (((load<uint32_t>(player + kPlayerFlags) >> 14) & 1) == 0) continue;
        if (((load<uint32_t>(player + kPlayerFlags) >> 13) & 1) == 0) continue;
        const float distance = guarded_length(load<float>(player + kPlayerX) - ballX, load<float>(player + kPlayerZ) - ballZ);
        if (distance > reach) continue;
        if (call::ai_pair_mark_rows_near_ball(record, player) == 0) continue;
        uint32_t cache = 0;
        if (load<int32_t>(record + kRecordFirst) == number)
            cache = record + kCacheFirst;
        else if (load<int32_t>(record + kRecordSecond) == number)
            cache = record + kCacheSecond;

        const uint32_t maskAddress = record + kRecordMasks + 4 * static_cast<uint32_t>(number);
        const uint32_t heightAddress = record + kRecordHeights + 4 * static_cast<uint32_t>(number);
        for (int32_t row = 0; row < kRowCount; ++row) {
            loop_back_edge(kRowLoop);
            const uint32_t rowBit = kRowBits + 4 * static_cast<uint32_t>(row);
            if ((load<uint32_t>(maskAddress) & op_shad(1, load<uint32_t>(rowBit))) == 0) continue;
            store<uint32_t>(maskAddress, load<uint32_t>(maskAddress) & ~op_shld(1, load<uint32_t>(rowBit)));
            for (int32_t key = load<int32_t>(kRowFirstKey + 4 * static_cast<uint32_t>(row));
                 !(key > load<int32_t>(kRowLastKey + 4 * static_cast<uint32_t>(row))); ++key) {
                loop_back_edge(kKeyLoop);
                const uint32_t keyBit = op_shad(1, static_cast<uint32_t>(key));
                const auto mark = [&] { store<uint32_t>(maskAddress, load<uint32_t>(maskAddress) | keyBit); };
                const auto mark_ball_height = [&] {
                    mark();
                    store<float>(heightAddress, load<float>(load<uint32_t>(world_now() + kWorldBall) + kObjectHeight));
                };
                float midX = 0.0f, midZ = 0.0f, cachedX = 0.0f, cachedZ = 0.0f;
                if (call::ai_pair_midpoint(player, key, midX, midZ) == 0) continue;
                const uint32_t nearBall = kKeyNearBall + 4 * static_cast<uint32_t>(key);
                const uint32_t nearPath = kKeyNearPath + 4 * static_cast<uint32_t>(key);

                bool cached = false;
                if (cache != 0) {
                    cached = call::ai_cached_pair_midpoint(record, number, key, cachedX, cachedZ) != 0;
                }
                if (cached) {
                    if (load<float>(nearBall) > guarded_length(cachedX - ballX, cachedZ - ballZ) ||
                        load<float>(nearBall) > guarded_length(midX - ballX, midZ - ballZ)) {
                        mark_ball_height();
                        continue;
                    }
                    const float stepX = midX - cachedX;
                    const float stepZ = midZ - cachedZ;
                    const float stepSquared = stepX * stepX + stepZ * stepZ;
                    const float backX = 0.0f - stepX, backZ = 0.0f - stepZ;
                    float stepLength = backX * backX + backZ * backZ;
                    stepLength = kMinSquared > stepLength ? 0.0f
                                                          : std::sqrt((0.0f - stepX) * (0.0f - stepX) +
                                                                      (0.0f - stepZ) * (0.0f - stepZ));
                    // A step longer than the lift: the checks against the line through the cached point and the
                    // midpoint; otherwise the checks against the ball's path below.
                    if (stepLength > lift) {
                        // The ball's nearest point on the line through the cached point along the step.
                        float offX = cachedX - ballX;
                        float offZ = cachedZ - ballZ;
                        const float t = kMinDivisor > stepSquared ? 0.0f : (stepX * offX + offZ * stepZ) / stepSquared;
                        const float alongZ = t * stepZ, alongX = t * stepX;
                        offZ = offZ - alongZ;
                        offX = offX - alongX;
                        if (!(load<float>(nearPath) > offX * offX + offZ * offZ)) continue;
                        offX = offX + ballX;
                        offZ = offZ + ballZ;
                        if (outside(offX, cachedX, midX)) continue;
                        if (outside(offZ, cachedZ, midZ)) continue;
                        mark_ball_height();
                        continue;
                    }
                } else {
                    if (load<float>(nearPath) >
                            gfx::vector_unit::planar_length_squared(endX - midX, endZ - midZ) ||
                        load<float>(nearPath) >
                            gfx::vector_unit::planar_length_squared(ballX - midX, ballZ - midZ)) {
                        mark_ball_height();
                        continue;
                    }
                }
                // The midpoint's nearest point on the ball's path from the path end.
                float offX = endX - midX;
                float offZ = endZ - midZ;
                const float t = kMinDivisor > spanSquared
                                    ? 0.0f
                                    : (offX * spanX + spanZ * offZ) / spanSquared;
                offX = offX - spanX * t;
                offZ = offZ - spanZ * t;
                if (!(load<float>(nearPath) > offX * offX + offZ * offZ)) continue;
                offX = offX + midX;
                offZ = offZ + midZ;
                if (outside(offX, endX, ballX)) continue;
                if (outside(offZ, endZ, ballZ)) continue;
                const float fromEnd = guarded_length(endX - offX, endZ - offZ);
                const float span = guarded_length(endX - ballX, endZ - ballZ);
                const float ratio = fromEnd / span;
                const uint32_t worldThen = world_now();
                const uint32_t end = load<uint32_t>(worldThen + kWorldPathEnd);
                const float endHeight = load<float>(end + kObjectHeight);
                const float ballHeight = load<float>(load<uint32_t>(worldThen + kWorldBall) + kObjectHeight);
                const float height = ratio * (ballHeight - endHeight) + endHeight;
                mark();
                store<float>(heightAddress, height);
            }
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07AB38, ai_pair_scan_mark_near_ball, game::player::pair_scan_mark_near_ball)
