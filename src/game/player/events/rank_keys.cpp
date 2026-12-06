// The 32 rank keys a team record keeps at +296 (bytes of the 13-entry key table 0C17AD81), refilled by
// player_handle_team_event_latch: in pairs drawn at random from the ranks the team's level meter allows, or - for a
// record whose word +120 is not 1 - as the whole table in order from a random start.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kComputeMeter = 0x0C0CD5DE;  // hud_compute_meter_level(level index, side) -> s8 level
constexpr uint32_t kRandomFloat = 0x0C10AA1C;   // rand_float_abs() -> [0, 1]; reads the context

constexpr uint32_t kKeysByRank = 0x0C17AD81;    // u8 key per rank (13 ranks)
constexpr uint32_t kGradeOfLevel = 0x0C140E54;  // u8 per meter level 0 .. 38

constexpr uint32_t kRecordSide = 0;     // s8
constexpr uint32_t kRecordMode = 120;   // word: 1 draws pairs
constexpr uint32_t kRecordKeys = 296;   // 32 bytes
constexpr uint32_t kKeysBytes = 32;

constexpr uint32_t kCtxOptions = 12;
constexpr uint32_t kOptionsLevel = 11;  // u8: 1 .. 5

constexpr int32_t kRankCount = 13, kTopRank = 12;
constexpr int32_t kMaxLevelIndex = 4, kMaxMeter = 38, kLowGrade = 3;

int32_t truncate(float value) { return static_cast<int32_t>(op_ftrc(value)); }

int8_t meter(int32_t levelIndex, uint32_t record) {
    return static_cast<int8_t>(call_game<int32_t>(kComputeMeter, levelIndex, int32_t{load<int8_t>(record + kRecordSide)}));
}

// A random rank: anywhere in the lower half for a low grade, else in 3.25 .. 13 (the upper three quarters).
int32_t random_rank(bool lowGrade, float ranks) {
    constexpr float kHalf = 0.5f, kUpperShare = 0.75f, kUpperStart = 3.25f;
    const float random = call_game<float>(kRandomFloat);
    if (lowGrade) return truncate(ranks * random * kHalf);
    return truncate(kUpperShare * (ranks * random) + kUpperStart);
}

}  // namespace

// player_update_meter_random @0C0FDA5C.
void fill_rank_keys(uint32_t record, ContextPointer context) {
    // r8..r13, fr12..fr15, the return address and 12 bytes of locals (the grade at +8, 13.0 spilled at +0 / +4).
    const GuestFrame frame(56);
    const float ranks = static_cast<float>(kRankCount);
    const uint32_t keys = record + kRecordKeys;
    if (load<uint32_t>(record + kRecordMode) != 1) {
        int32_t rank = truncate(ranks * call_game<float>(kRandomFloat));
        for (uint32_t key = keys;;) {
            if (++rank >= kRankCount) rank = 0;
            store<uint8_t>(key, load<uint8_t>(kKeysByRank + static_cast<uint32_t>(rank)));
            ++key;
            if (key >= keys + kKeysBytes) break;
            loop_back_edge(0x0C0FDB9E);
        }
        return;
    }

    int32_t levelIndex = static_cast<int32_t>(load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsLevel)) - 1;
    if (levelIndex < 0) {
        levelIndex = 0;
    } else if (levelIndex > kMaxLevelIndex) {
        levelIndex = kMaxLevelIndex;
    }
    int32_t level;
    if (meter(levelIndex, record) < 0) {
        level = 0;
    } else if (meter(levelIndex, record) > kMaxMeter) {
        level = kMaxMeter;
    } else {
        level = meter(levelIndex, record);
    }
    const int32_t grade = load<uint8_t>(kGradeOfLevel + static_cast<uint32_t>(level));
    store<int32_t>(frame[8], grade);
    for (uint32_t first = keys, second = keys + 1;;) {
        const bool lowGrade = !(grade > kLowGrade);
        store<float>(frame[lowGrade ? 4 : 0], ranks);
        const int32_t a = random_rank(lowGrade, ranks);
        int32_t b = random_rank(lowGrade, ranks);
        if (a == b) b += a == kTopRank ? -1 : 1;
        const uint8_t keyA = load<uint8_t>(kKeysByRank + static_cast<uint32_t>(a));
        const uint8_t keyB = load<uint8_t>(kKeysByRank + static_cast<uint32_t>(b));
        store<uint8_t>(first, keyA);
        store<uint8_t>(second, keyB);
        first += 2;
        second += 2;
        if (first >= keys + kKeysBytes) break;
        loop_back_edge(0x0C0FDAF0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FDA5C, player_update_meter_random, game::player::fill_rank_keys)
