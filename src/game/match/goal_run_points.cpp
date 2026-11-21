// Counting step of the goal scoring: for one run of consecutive events of a goal record that belong to the same
// side, replays the frames of the run and counts the players of the other side who come within `reach` of the ball.
// A goal record keeps its events from +24, 12 bytes each: the frame number (s16 at +0) and the player slot (byte at
// +2; slot / 11 is the team). The side the goal was scored for is the bit field at +10 (as goal_score_build_up
// reads it).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReadBallFrame = 0x0C0D09F8;     // replay_read_kind1_record(frame, 0): ball -> kBall*
constexpr uint32_t kReadPlayersFrame = 0x0C0D1696;  // replay_read_kind3_record(frame, 0): players -> kPlayer*

// Where the frame readers leave the ball (three floats: x, y, z) and, per player slot, each coordinate.
constexpr uint32_t kBallX = 0x0C29DD28, kBallY = 0x0C29DD2C, kBallZ = 0x0C29DD30;
constexpr uint32_t kPlayerX = 0x0C29DF48, kPlayerY = 0x0C29DFA0, kPlayerZ = 0x0C29DFF8;

constexpr uint32_t kScoringSideField = 10, kScoringSideBits = 1026;
constexpr uint32_t kEvents = 24, kEventSize = 12;
constexpr uint32_t kEventFrame = 0, kEventPlayerSlot = 2;
constexpr int32_t kPlayersPerTeam = 11;
constexpr int32_t kFrameStep = 2;

constexpr uint32_t kSavedBytes = 36;                // six registers, fr15, pr and macl the original pushed
constexpr uint32_t kLocalsBytes = 32;
constexpr uint32_t kFlags = 20;                     // eleven bytes in the locals: players already counted

uint32_t event_address(uint32_t goal, int32_t index) {
    return goal + kEvents + kEventSize * static_cast<uint32_t>(index);
}

// Which team an event's player slot belongs to (slot / 11), through the game's float division.
uint32_t event_team(uint32_t event) {
    return static_cast<uint32_t>(game_div(load<int8_t>(event + kEventPlayerSlot), kPlayersPerTeam));
}

float distance_to_ball(uint32_t slot) {
    const uint32_t offset = 4 * slot;
    g_cpu.fr.f[4] = load<float>(kBallX) - load<float>(kPlayerX + offset);
    g_cpu.fr.f[5] = load<float>(kBallY) - load<float>(kPlayerY + offset);
    g_cpu.fr.f[6] = load<float>(kBallZ) - load<float>(kPlayerZ + offset);
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return std::sqrt(g_cpu.fr.f[7]);
}

// The original keeps the reach in fr15 for the whole call and restores the caller's value on return.
class ReachRegister {
public:
    explicit ReachRegister(float reach) : saved_(g_cpu.fr.u[15]) { g_cpu.fr.f[15] = reach; }
    ~ReachRegister() { g_cpu.fr.u[15] = saved_; }
    ReachRegister(const ReachRegister&) = delete;
    ReachRegister& operator=(const ReachRegister&) = delete;

private:
    uint32_t saved_;
};

}  // namespace

int32_t goal_score_run_points(uint32_t goal, int32_t from, int32_t to, float reach) {
    SavedMacl savedMacl;
    ReachRegister reachRegister(reach);
    GuestFrame frame(kSavedBytes + kLocalsBytes);

    const uint32_t side = bitfield_extract_s16(goal + kScoringSideField, kScoringSideBits);
    // The players counted are those of the other side: slots from 11 * (1 - side).
    const int32_t firstSlot = static_cast<int32_t>(multiply_32(kPlayersPerTeam, 1u - side));
    const uint32_t firstEvent = event_address(goal, from);
    uint32_t lastEvent = event_address(goal, to);
    for (uint32_t i = 0; i < kPlayersPerTeam; ++i) store<uint8_t>(frame[kFlags + i], 0);

    if (event_team(firstEvent) == side) {
        // Extend the run while the next event is still the same side's.
        int32_t last = from;
        if (!(last >= to)) {
            for (;;) {
                lastEvent = event_address(goal, last) + kEventSize;
                if (event_team(lastEvent) != side) {
                    lastEvent = event_address(goal, last);
                    break;
                }
                ++last;
                if (last >= to) break;
            }
        }
        if (last != from) {
            // Replay every second frame of the run, flagging each player who gets within reach of the ball.
            int32_t replayFrame = load<int16_t>(firstEvent + kEventFrame);
            while (replayFrame < load<int16_t>(lastEvent + kEventFrame)) {
                call_game<void>(kReadBallFrame, static_cast<uint32_t>(replayFrame), 0u);
                call_game<void>(kReadPlayersFrame, static_cast<uint32_t>(replayFrame), 0u);
                for (uint32_t i = 0; i < kPlayersPerTeam; ++i) {
                    if (load<int8_t>(frame[kFlags + i]) != 0) continue;
                    if (reach > distance_to_ball(static_cast<uint32_t>(firstSlot) + i)) {
                        store<uint8_t>(frame[kFlags + i], 1);
                    }
                }
                replayFrame += kFrameStep;
            }
        }
    }

    int32_t counted = 0;
    for (uint32_t i = 0; i < kPlayersPerTeam; ++i) {
        if (load<int8_t>(frame[kFlags + i]) != 0) ++counted;
    }
    return counted;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D9EE8, goal_score_run_points, game::match::goal_score_run_points)
