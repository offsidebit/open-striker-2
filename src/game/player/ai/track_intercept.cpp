// Interception of the event track by a player: the match keeps a ring of future positions (the event track, read with
// match_track_pos / match_track_sample_at). Given the player's own position and speed, this finds the first track
// entry the player can reach - an entry whose distance is within speed * (steps from now) + 0.5 - and fills the
// target record with it (position, heading code, number of steps). The context (r14) is the match context, whose
// +4 record holds the track (counter at +4, end at +8).
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTrackPosFunction = 0x0C071DB2;       // match_track_pos(track, index, &x, &z)
constexpr uint32_t kTrackSampleFunction = 0x0C071D50;    // match_track_sample_at(track, index, &x, &y, &z (stack))
constexpr uint32_t kQueueFindFunction = 0x0C071A70;      // match_queue_a_find(track, index, &x, &z) -> distance code
constexpr uint32_t kCopyContextPoint = 0x0C068958;       // ai_copy_context_point(out, record, player, 0)
constexpr uint32_t kStepsUntilEntry = 0x0C0686AE;        // ai_steps_until_entry(record, player) -> steps

// The player: +3328 holds the motion record, +1136/+1144 the player's x/z, +13/+14 flags used to find the
// animation key record in the context's table (+84, one word per key).
constexpr uint32_t kPlayerMotion = 3328;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerFlagA = 13;        // s8
constexpr uint32_t kPlayerKeyIndex = 14;     // s8: index into the context's key table
constexpr uint32_t kPlayerPhase = 68;        // s16
constexpr uint32_t kContextKeyTable = 84;
constexpr uint32_t kKeyFlag = 13;            // s8 of a key record

// The motion record.
constexpr uint32_t kMotionMode = 236;        // u8: 1 = the target is given directly by the action record
constexpr uint32_t kMotionAction = 628;      // the embedded action record (also passed on as a pointer)
constexpr uint32_t kMotionSpeed = 604;       // float: the player's speed per step before scaling

// The action record (at kMotionAction); its first word points at the target descriptor.
constexpr uint32_t kActionDirectHeading = 224;   // s16, used when the mode is 1
constexpr uint32_t kActionDirectA = 256, kActionDirectB = 264, kActionDirectC = 268;   // floats, same
constexpr uint32_t kDescriptorKind = 16, kDescriptorSub = 17, kDescriptorClass = 18;   // u8 each

// The track record behind the context's +4 word.
constexpr uint32_t kTrackCounter = 4, kTrackEnd = 8;

// The target record being filled (the first argument).
constexpr uint32_t kOutSteps = 2;            // s16: steps to the target (at most 511)
constexpr uint32_t kOutX = 4, kOutZ = 8;     // floats: target position
constexpr uint32_t kOutIndex = 12;           // s16: track index (or steps when the target is not on the track)
constexpr uint32_t kOutPointX = 16, kOutPointA = 20, kOutPointZ = 24;   // floats: the sampled point

constexpr uint32_t kFrameBytes = 44 + 44;    // locals plus the saved registers the original pushed
constexpr uint32_t kLocalPointX = 0, kLocalPointZ = 4, kLocalSample = 20, kLocalContextPoint = 36;

constexpr float kDefaultSpeedScale = 0x1.0ac082p-3f;     // speed scale for descriptor classes other than 4
constexpr float kClassFourSpeedScale = 0x1.334d68p-3f;  // speed scale for descriptor class 4
constexpr float kReachBias = 0.5f;
constexpr float kTinyDistanceSquared = 0x1.ad7f28p-24f;  // below this the distance counts as zero
constexpr float kSampleNearLimit = 0x1.33333p+0f;        // sample value below which the target is the point itself
constexpr float kMaxSteps = 511.0f;
constexpr int32_t kMaxStepsCode = 511;
constexpr int32_t kMaxDoublings = 9;
constexpr int32_t kMaxBisections = 8;

// Squared distance of (x, z) from the player, summed as the original's dot product (so rounding matches).
float distance_squared(float playerX, float playerZ, float x, float z) {
    g_cpu.fr.f[4] = playerX - x;
    g_cpu.fr.f[5] = playerZ - z;
    g_cpu.fr.f[6] = 0.0f;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return g_cpu.fr.f[7];
}

// The distance the player covers in `steps` steps plus the bias, squared.
float reach_squared(float speed, int32_t steps) {
    const float reach = speed * static_cast<float>(steps) + kReachBias;
    return reach * reach;
}

// Divides by two rounding toward zero.
int32_t halve(int32_t value) { return value / 2; }

// The distance from the player to the point at (x, z) in steps of the player's speed, saturated at 511.
int32_t steps_to_point(float playerX, float playerZ, float x, float z, float speed) {
    const float dz = playerZ - z;
    const float dx = playerX - x;
    float squared = dz * dz;
    squared = dx * dx + squared;
    float distance = 0.0f;
    if (!(kTinyDistanceSquared > squared)) distance = std::sqrt(squared);
    distance = distance / speed;
    if (kMaxSteps > distance) return static_cast<int32_t>(op_ftrc(distance));
    return kMaxStepsCode;
}

}  // namespace

int32_t track_intercept_point(uint32_t out, uint32_t player, uint32_t outX, uint32_t outZ, ContextPointer context) {
    SavedCalleeSavedFloats savedFloats;
    const uint32_t motion = load<uint32_t>(player + kPlayerMotion);
    const uint32_t action = motion + kMotionAction;
    const uint32_t descriptor = load<uint32_t>(action);
    float playerX = load<float>(player + kPlayerX);
    float playerZ = load<float>(player + kPlayerZ);

    GuestFrame frame(kFrameBytes);

    if (load<uint8_t>(motion + kMotionMode) == 1) {
        // The action record already names the target: copy it out.
        const float a = load<float>(action + kActionDirectB);
        store<float>(outX, a);
        store<float>(out + kOutX, a);
        store<float>(out + kOutPointX, a);
        const float b = load<float>(action + kActionDirectC);
        store<float>(outZ, b);
        store<float>(out + kOutZ, b);
        store<float>(out + kOutPointZ, b);
        store<float>(out + kOutPointA, load<float>(action + kActionDirectA));
        const int16_t heading = load<int16_t>(action + kActionDirectHeading);
        store<int16_t>(out + kOutSteps, heading);
        store<int16_t>(out + kOutIndex, heading);
        return 1;
    }

    // The player's speed per step, scaled for the kind of target.
    float speed = load<float>(motion + kMotionSpeed);
    if (load<uint8_t>(descriptor + kDescriptorClass) == 4) {
        speed *= kClassFourSpeedScale;
    } else {
        speed *= kDefaultSpeedScale;
    }

    const uint32_t track = load<uint32_t>(context.address + 4);
    const int32_t entryCount =
        static_cast<int32_t>(load<uint32_t>(track + kTrackEnd) - load<uint32_t>(track + kTrackCounter));

    // Steps the player needs before it can start moving, which shift the whole search.
    int32_t lead = 0;
    const int8_t flag = load<int8_t>(player + kPlayerFlagA);
    bool useLead = flag == 0;
    if (useLead) {
        const uint32_t keySlot = static_cast<uint32_t>(load<int8_t>(player + kPlayerKeyIndex));
        const uint32_t key = load<uint32_t>(context.address + kContextKeyTable + 4 * keySlot);
        useLead = load<int8_t>(key + kKeyFlag) == 0;
    }
    if (useLead) {
        call_game<void>(kCopyContextPoint, frame[kLocalContextPoint], action, player, 0u);
        playerX = load<float>(frame[kLocalContextPoint]);
        playerZ = load<float>(frame[kLocalContextPoint + 4]);
        lead += call_game<int32_t>(kStepsUntilEntry, action, player);
        if (load<uint8_t>(descriptor + kDescriptorKind) != 2) lead += 65;
        if (load<uint8_t>(descriptor + kDescriptorSub) >= 71 && load<int16_t>(player + kPlayerPhase) != 1) lead += 21;
        speed = load<float>(motion + kMotionSpeed) * kDefaultSpeedScale;
    }

    // Search the track: first double the index until an entry is out of reach, then bisect.
    int32_t index = 1 + lead;
    bool reachable = false;
    const auto reach_test = [&](int32_t candidate, float& distSquared, float& reachSquaredValue) {
        call_game<void>(kTrackPosFunction, track, static_cast<uint32_t>(candidate), frame[kLocalPointX],
                        frame[kLocalPointZ]);
        distSquared = distance_squared(playerX, playerZ, load<float>(frame[kLocalPointX]),
                                       load<float>(frame[kLocalPointZ]));
        reachSquaredValue = reach_squared(speed, candidate - lead + 1);
    };
    float distSquared = 0.0f, reachSquaredValue = 0.0f;
    for (int32_t doublings = 1;;) {
        if (index >= entryCount) {
            index = entryCount;
            break;
        }
        reach_test(index, distSquared, reachSquaredValue);
        if (!(distSquared > reachSquaredValue)) {
            reachable = true;
            break;
        }
        index += index;
        if (++doublings > kMaxDoublings) break;
    }

    int32_t low = halve(index);
    int32_t high = index;
    index = halve(high + low);
    for (int32_t round = 1;;) {
        reach_test(index, distSquared, reachSquaredValue);
        if (distSquared > reachSquaredValue) {
            low = index;
            index = halve(index + high);
        } else if (reachSquaredValue > distSquared) {
            high = index;
            index = halve(low + index);
            reachable = true;
        } else {
            reachable = true;
            break;
        }
        if (++round > kMaxBisections) break;
    }

    if (reachable) {
        // Sample the entry found; the third output (z) is the fifth argument, passed on the stack.
        {
            PushedWords pushed{frame[kLocalPointZ]};
            call_game<void>(kTrackSampleFunction, track, static_cast<uint32_t>(index), frame[kLocalPointX],
                            frame[kLocalSample]);
        }
        store<float>(out + kOutPointX, load<float>(frame[kLocalPointX]));
        store<float>(out + kOutPointA, load<float>(frame[kLocalSample]));
        store<float>(out + kOutPointZ, load<float>(frame[kLocalPointZ]));
        store<int16_t>(out + kOutIndex, static_cast<int16_t>(index));
        if (kSampleNearLimit > load<float>(frame[kLocalSample])) {
            // A sample close to the player: the target is the point itself.
            const float x = load<float>(frame[kLocalPointX]);
            store<float>(outX, x);
            store<float>(out + kOutX, x);
            const float z = load<float>(frame[kLocalPointZ]);
            store<float>(outZ, z);
            store<float>(out + kOutZ, z);
            store<int16_t>(out + kOutSteps, static_cast<int16_t>(index));
            return 1;
        }
        const int32_t found = call_game<int32_t>(kQueueFindFunction, track, static_cast<uint32_t>(index),
                                                 frame[kLocalPointX], frame[kLocalPointZ]);
        if (found < 0) {
            // No queue entry at or past it: aim at the current track entry.
            const uint32_t current = load<uint32_t>(context.address + 4);
            const uint32_t remaining = load<uint32_t>(current + kTrackEnd) - load<uint32_t>(current + kTrackCounter);
            call_game<void>(kTrackPosFunction, current, remaining, frame[kLocalPointX], frame[kLocalPointZ]);
        }
        const float x = load<float>(frame[kLocalPointX]);
        const float z = load<float>(frame[kLocalPointZ]);
        store<int16_t>(out + kOutSteps, static_cast<int16_t>(steps_to_point(playerX, playerZ, x, z, speed)));
        store<float>(outX, x);
        store<float>(out + kOutX, x);
        store<float>(outZ, z);
        store<float>(out + kOutZ, z);
        return 1;
    }

    // Nothing reachable: take the sample at the current end of the track and aim at it.
    const uint32_t current = load<uint32_t>(context.address + 4);
    const uint32_t remaining = load<uint32_t>(current + kTrackEnd) - load<uint32_t>(current + kTrackCounter);
    {
        PushedWords pushed{frame[kLocalPointZ]};
        call_game<void>(kTrackSampleFunction, current, remaining, frame[kLocalPointX], frame[kLocalSample]);
    }
    const float x = load<float>(frame[kLocalPointX]);
    const float z = load<float>(frame[kLocalPointZ]);
    store<int16_t>(out + kOutSteps, static_cast<int16_t>(steps_to_point(playerX, playerZ, x, z, speed)));
    store<float>(outX, x);
    store<float>(out + kOutX, x);
    store<float>(out + kOutPointX, x);
    store<float>(out + kOutPointA, load<float>(frame[kLocalSample]));
    store<float>(outZ, z);
    store<float>(out + kOutZ, z);
    store<float>(out + kOutPointZ, z);
    store<int16_t>(out + kOutIndex, load<int16_t>(out + kOutSteps));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BCA84, ai_track_intercept_point, game::player::track_intercept_point)
