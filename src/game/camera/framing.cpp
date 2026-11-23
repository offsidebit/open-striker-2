// The camera's per-frame situation flags and its three framing values.
//
// camera_update_framing runs once a frame (from match_players_frame_update). It sets six flag bytes
// at 0C285C28.. from the match phase, the demonstration counter and two
// tracked x positions, then counts the players whose flags word has bit
// 0x2000 set, smooths that count over four frames and picks the three floats
// at 0C285C48 / 0C285C4C / 0C285C50 from small tables by the result. The
// floats are read by the camera code; which camera parameter each one is
// (distance, height, angle...) is not established, so they are named by
// position. The tables are spelled out exactly as the original selects them.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "sh4ctx.h"

namespace vs2::game::camera {
namespace {

// Flag bytes.
constexpr uint32_t kFarOut = 0x0C285C28;          // a tracked |x| beyond 33.37
constexpr uint32_t kPhaseGroupA = 0x0C285C29;     // phases 14/16/17 at stage 9
constexpr uint32_t kPhaseGroupB = 0x0C285C2A;     // phases 14/16/17 at another stage
constexpr uint32_t kPhase13Early = 0x0C285C2B;    // phase 13, steps 0..2, 4 and 5
constexpr uint32_t kDemoWindow = 0x0C285C2C;      // mode 1 with the demonstration frame in 930..1129
constexpr uint32_t kStopped = 0x0C285C2D;         // play stopped (0C29E168 == 5 or a set-piece phase)

// The smoothed count: a running index, the average and the last four counts.
constexpr uint32_t kCountIndex = 0x0C285C30;      // u32, incremented every frame
constexpr uint32_t kCountAverage = 0x0C285C34;    // s32
constexpr uint32_t kCountHistory = 0x0C285C38;    // four s32

// The three framing values.
constexpr uint32_t kFramingA = 0x0C285C48, kFramingB = 0x0C285C4C, kFramingC = 0x0C285C50;

constexpr uint32_t kPlayStateByte = 0x0C29E168;   // s8
constexpr uint32_t kDemoFrame = 0x0C29E19E;       // u16

constexpr uint32_t kPlayerCount = 22, kPlayerStride = 4096;
constexpr uint32_t kPlayerFlags = 28, kPlayerFlagBit = 0x2000;
constexpr uint32_t kPlayerCode = 19, kPlayerCodeCopy = 3774;    // s8, copied when the bit is set
constexpr int8_t kPlayerCodeClear = 4;

struct Framing {
    float a, b, c;
};

void set_framing(const Framing& f) {
    store<float>(kFramingA, f.a);
    store<float>(kFramingB, f.b);
    store<float>(kFramingC, f.c);
}

void set_flag(uint32_t address, bool value) { store<uint8_t>(address, value ? 1 : 0); }

}  // namespace

void update_framing(ContextPointer context) {
    constexpr uint32_t kBallRecord = 0x04, kTrackedX = 14692, kTrackedObject = 14488, kObjectX = 8;
    constexpr float kFarLimit = 33.37f;    // 0x42057AE1
    const uint32_t state = load<uint32_t>(context.address + 0x34);
    const auto stage = [&] { return load<int16_t>(state + 0x12); };
    const int32_t phase = load<int16_t>(state + 0x10);
    const uint32_t ball = load<uint32_t>(context.address + kBallRecord);

    set_flag(kFarOut,
             std::fabs(load<float>(ball + kTrackedX)) > kFarLimit ||
                 std::fabs(load<float>(load<uint32_t>(load<uint32_t>(context.address + kBallRecord) + kTrackedObject) +
                                       kObjectX)) > kFarLimit);

    bool early = false;
    if (phase == 13) {
        const auto step = [&] { return load<int16_t>(state + 0x14); };
        early = !(step() >= 3) || step() == 4 || step() == 5;
    }
    set_flag(kPhase13Early, early);

    constexpr int32_t kWindowStart = 930, kWindowEnd = 1130;
    const auto demo_frame = [] { return static_cast<int32_t>(load<uint16_t>(kDemoFrame)); };
    set_flag(kDemoWindow,
             load<int16_t>(state + 0x04) == 1 && demo_frame() >= kWindowStart && demo_frame() < kWindowEnd);

    if (phase == 14 || phase == 16 || phase == 17) {
        set_flag(kPhaseGroupA, stage() == 9);
        set_flag(kPhaseGroupB, stage() != 9);
    } else {
        set_flag(kPhaseGroupA, false);
        set_flag(kPhaseGroupB, false);
    }

    const bool stopped = load<int8_t>(kPlayStateByte) == 5 || phase == 8 || phase == 9 || phase == 3 || phase == 4 ||
                         phase == 5 || phase == 10;
    set_flag(kStopped, stopped);

    // Players with the flag bit copy their code byte; the others get 4.
    int32_t count = 0;
    uint32_t player = load<uint32_t>(context.address + 196);
    for (uint32_t i = 0; i < kPlayerCount; ++i, player += kPlayerStride) {
        if ((load<uint32_t>(player + kPlayerFlags) & kPlayerFlagBit) != 0) {
            store<int8_t>(player + kPlayerCodeCopy, load<int8_t>(player + kPlayerCode));
            ++count;
        } else {
            store<int8_t>(player + kPlayerCodeCopy, kPlayerCodeClear);
        }
    }

    // (count - 6) / 2, clamped to 0..5, averaged with the three before.
    constexpr int32_t kHistory = 4;
    int32_t level = (count - 6) / 2;
    if (level < 0) {
        level = 0;
    } else if (level > 5) {
        level = 5;
    }
    store<int32_t>(kCountHistory + 4 * (load<uint32_t>(kCountIndex) & 3), level);
    int32_t sum = 0;
    for (uint32_t i = 0; i < kHistory; ++i) sum += load<int32_t>(kCountHistory + 4 * i);
    store<int32_t>(kCountAverage, game_div(sum, kHistory));
    store<uint32_t>(kCountIndex, load<uint32_t>(kCountIndex) + 1);

    // Each table has a row per average 0..5; other averages leave the values
    // as they are. Phase 7 uses one fixed row.
    const int32_t average = load<int32_t>(kCountAverage);
    const auto pick = [average](const Framing(&table)[6]) {
        if (average >= 0 && average <= 5) set_framing(table[average]);
    };
    if (load<int8_t>(kPlayStateByte) == 5 || load<int16_t>(state + 0x04) == 6) {
        static constexpr Framing kStoppedTable[6] = {{12, 20, 45}, {10, 18, 40}, {8, 16, 35},
                                                     {6, 14, 30},  {4, 11, 25},  {2, 8, 20}};
        pick(kStoppedTable);
    } else if (phase == 0 || phase == 1 || phase == 14 || phase == 16 || phase == 17 || phase == 18 || phase == 19) {
        static constexpr Framing kRestartTable[6] = {{12, 20, 64}, {10, 18, 64}, {8, 16, 64},
                                                     {6, 14, 64},  {6, 11, 64},  {6, 8, 64}};
        pick(kRestartTable);
    } else if (phase == 9) {
        static constexpr Framing kPhase9Table[6] = {{0, 8, 19.5f}, {0, 7, 19},    {0, 6, 18.5f},
                                                    {0, 5, 18},    {0, 4, 17.5f}, {0, 3, 17}};
        pick(kPhase9Table);
    } else if (phase == 7) {
        set_framing({0, 12, 32});
    } else if (load<int8_t>(kFarOut) == 0) {
        static constexpr Framing kNearTable[6] = {{10, 18, 38}, {8, 14, 32}, {4, 10, 26},
                                                  {0, 6, 20},   {0, 2, 16},  {0, 0, 12}};
        pick(kNearTable);
    } else {
        static constexpr Framing kFarTable[6] = {{8, 16, 38}, {4, 12, 32}, {0, 8, 26},
                                                 {0, 4, 20},  {0, 0, 16},  {0, 0, 12}};
        pick(kFarTable);
    }
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0E0660, camera_update_framing, game::camera::update_framing)
