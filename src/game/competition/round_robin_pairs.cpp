// The match pairs of a league: every team of a competition record against every other once, in the order a
// greedy pass over the team pairs gives. The pairs go to record + 4580 (two team bytes per match, the side order
// by the teams' bytes at record + 6064: the lower one first); the head-to-head table (hud/head_to_head_results.cpp)
// later finds each match's teams there.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kTeamCount = 1;          // s8
constexpr uint32_t kMatchPairs = 4580;      // 2 bytes per match
constexpr uint32_t kTeamOrder = 6064;       // s8 per team; 2 bytes apart

// The frame: 12200 bytes of locals. +0 the pass length (teams squared), +4 the first team's row, +8 the current
// step's flag, +12 the match count, +16/+20 the first team as bytes, +24/+28 the first team times 2 and 4;
// +32 the 39 x 39 "not yet played" matrix (156-byte rows), +6116 one flag per step of the pass (1521 words).
constexpr uint32_t kFrameBytes = 12232;      // 12200 of locals, r8..r13, pr and macl
constexpr uint32_t kPassLength = 0, kFirstRow = 4, kStepFlag = 8, kMatchCount = 12;
constexpr uint32_t kFirstByteA = 16, kFirstByteB = 20, kFirstTimes2 = 24, kFirstTimes4 = 28;
constexpr uint32_t kMatrix = 32, kSteps = 6116, kStepsBytes = 6084;
constexpr uint32_t kMaxTeams = 39, kRowBytes = 156;

}  // namespace

// hud_draw_box_clamped (competition_build_league_pairs): clears the matrix diagonal (every other cell 1) and sets
// every step flag; then for each step s of a pass of n * n steps still flagged, with team a = s mod n, finds the
// first later step t still flagged whose team b = t mod n has not met a, and records the match a-b: both cells and
// both steps' flags cleared, the pair stored and counted. MACL is saved and restored.
void build_league_pairs(uint32_t record) {
    const SavedMacl savedMacl;
    GuestFrame frame(kFrameBytes);
    const uint32_t n = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kTeamCount)));
    const uint32_t steps = frame[kSteps];
    store<uint32_t>(frame[kMatchCount], 0);
    for (uint32_t p = steps;;) {
        store<uint32_t>(p, 1);
        p += 4;
        if (p >= steps + kStepsBytes) break;
        loop_back_edge(0x0C081C78);
    }
    for (int32_t i = 0;;) {
        const uint32_t row = multiply_32(static_cast<uint32_t>(i), kRowBytes) + frame[kMatrix];
        for (int32_t j = 0;;) {
            store<uint32_t>(row + 4 * static_cast<uint32_t>(j), i == j ? 0 : 1);
            if (++j >= static_cast<int32_t>(kMaxTeams)) break;
            loop_back_edge(0x0C081C94);
        }
        if (++i >= static_cast<int32_t>(kMaxTeams)) break;
        loop_back_edge(0x0C081C88);
    }
    store<uint32_t>(frame[kPassLength], multiply_32(n, n));

    const uint32_t pairs = record + kMatchPairs, order = record + kTeamOrder;
    for (int32_t s = 0; s < load<int32_t>(frame[kPassLength]); ++s) {
        loop_back_edge(0x0C081CDC);
        const uint32_t flag = steps + 4 * static_cast<uint32_t>(s);
        store<uint32_t>(frame[kStepFlag], flag);
        if (load<uint32_t>(flag) == 0) continue;
        const uint32_t matchOffset = load<uint32_t>(frame[kMatchCount]) << 1;
        const int32_t a = game_mod(s, static_cast<int32_t>(n));
        store<uint32_t>(frame[kFirstRow], multiply_32(static_cast<uint32_t>(a), kRowBytes) + frame[kMatrix]);
        store<uint32_t>(frame[kFirstTimes4], static_cast<uint32_t>(a) << 2);
        store<uint32_t>(frame[kFirstTimes2], static_cast<uint32_t>(a) << 1);
        store<uint8_t>(frame[kFirstByteA], static_cast<uint8_t>(a));
        store<uint8_t>(frame[kFirstByteB], static_cast<uint8_t>(a));
        int32_t t = s + 1;
        if (t >= load<int32_t>(frame[kPassLength])) continue;
        for (;;) {
            if (load<uint32_t>(steps + 4 * static_cast<uint32_t>(t)) != 0 &&
                load<uint32_t>(load<uint32_t>(frame[kFirstRow]) +
                               (static_cast<uint32_t>(game_mod(t, static_cast<int32_t>(n))) << 2)) != 0) {
                const int32_t b = game_mod(t, static_cast<int32_t>(n));
                const uint32_t rowB = multiply_32(static_cast<uint32_t>(b), kRowBytes);
                store<uint32_t>(load<uint32_t>(frame[kFirstRow]) + (static_cast<uint32_t>(b) << 2), 0);
                store<uint32_t>(rowB + frame[kMatrix] + load<uint32_t>(frame[kFirstTimes4]), 0);
                store<uint32_t>(load<uint32_t>(frame[kStepFlag]), 0);
                store<uint32_t>(steps + 4 * static_cast<uint32_t>(t), 0);
                const int32_t orderA = load<int8_t>(load<uint32_t>(frame[kFirstTimes2]) + order);
                const int32_t orderB = load<int8_t>((static_cast<uint32_t>(b) << 1) + order);
                const uint32_t pair = pairs + matchOffset;
                if (orderA < orderB) {
                    store<uint8_t>(pair, static_cast<uint8_t>(load<int8_t>(frame[kFirstByteA])));
                    store<uint8_t>(pair + 1, static_cast<uint8_t>(b));
                } else {
                    store<uint8_t>(pair + 1, static_cast<uint8_t>(load<int8_t>(frame[kFirstByteB])));
                    store<uint8_t>(pair, static_cast<uint8_t>(b));
                }
                store<uint32_t>(frame[kMatchCount], load<uint32_t>(frame[kMatchCount]) + 1);
                t = load<int32_t>(frame[kPassLength]);
            }
            ++t;
            if (t >= load<int32_t>(frame[kPassLength])) break;
            loop_back_edge(0x0C081D26);
        }
    }
    g_cpu.t = 1;   // the pass's last cmp/ge
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C081C50, hud_draw_box_clamped, game::competition::build_league_pairs)
