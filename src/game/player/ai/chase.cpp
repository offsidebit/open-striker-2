// AI step records of the chase family. An AI step record holds the other player (+0), its own player (+4), a state
// byte (+11), a sub-state byte (+14) and a "chase started" word (+104). The chase step aims the player at a point
// produced by sub_0c068958, clamped across the pitch, and keeps the distance from the other player up to date.
// Where the context (r14) is read it is a ContextPointer whose fields are named by offset only.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepOther = 0;        // word: the other player
constexpr uint32_t kStepPlayer = 4;       // word: the player the step drives
constexpr uint32_t kStepState = 11;       // byte: step state
constexpr uint32_t kStepSubState = 14;    // byte: step sub-state
constexpr uint32_t kStepChasing = 104;    // word: 1 once the chase target has been set
constexpr uint8_t kStateChase = 7;

// Player records.
constexpr uint32_t kPlayerZoneRecord = 628;    // embedded record passed to sub_0c068958; its word +0 is a descriptor
constexpr uint32_t kZoneDescriptorKind = 18;   // byte of that descriptor: 7 disables the chase target
constexpr uint32_t kPlayerTargetCode = 132;    // word passed to player_set_target_pos
constexpr uint32_t kPlayerTimer = 264;         // word: step timer
constexpr uint32_t kPlayerDistance = 544;      // float: distance to the other player
constexpr uint32_t kPlayerNearFlag = 675;      // byte: set when sub_0c09cb84 reports 0
constexpr uint32_t kPlayerStateCode = 964;     // byte: the player's AI state code
constexpr uint32_t kPlayerX = 1136;            // float position x
constexpr uint32_t kPlayerZ = 1144;            // float position z
constexpr int32_t kChaseTimer = 25;

constexpr float kAcrossLimit = 0x1.9F3332p+5f;   // game value 51.8999977
constexpr float kZeroDistance = 0x1.AD7F28p-24f; // game value 9.99999941e-08: below it the distance is 0

constexpr uint32_t kChaseTarget = 0x0C068958;     // ai_copy_context_point(out x/z, zone record, other, 0)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;    // player_set_target_pos(player, mode, code, x, z)
constexpr uint32_t kThresholdCheck =
    0x0C09CB84;  // player_target_action_code_ge_71(step): non-zero when over a threshold
constexpr uint32_t kChaseFollowUp = 0x0C0A0EE4;   // ai_update_follow(step)
constexpr uint32_t kChaseStep = 0x0C0A3FBC;       // the chase step below

}  // namespace

// One chase step. Returns the step's sub-state byte as it is left (1 becomes 2); fr0 keeps what the last callee
// left, as in the original.
int32_t chase_step(uint32_t step) {
    GuestFrame frame(40);  // seven saved registers (two of them floats), return address and the target x/z
    const uint32_t player = load<uint32_t>(step + kStepPlayer);
    const uint32_t other = load<uint32_t>(step + kStepOther);
    const uint32_t zoneRecord = player + kPlayerZoneRecord;
    const bool targetAllowed = load<uint8_t>(load<uint32_t>(zoneRecord) + kZoneDescriptorKind) != kStateChase;
    if (targetAllowed && load<uint32_t>(step + kStepChasing) == 0) {
        call_game<void>(kChaseTarget, frame[0], zoneRecord, other, 0u);
        float x = load<float>(frame[0]);
        const float z = load<float>(frame[4]);
        int32_t mode = 1;
        // Clamp x into [-limit, limit]; a clamped target uses mode 4.
        if (x > kAcrossLimit) {
            mode = 4;
            x = kAcrossLimit;
        } else if (-kAcrossLimit > x) {
            mode = 4;
            x = -kAcrossLimit;
        }
        call_game<void>(kSetTargetPos, player, mode, load<uint32_t>(player + kPlayerTargetCode), x, z);

        const float dx = load<float>(other + kPlayerX) - x;
        const float dz = load<float>(other + kPlayerZ) - z;
        const float squared = dx * dx + dz * dz;
        store<float>(player + kPlayerDistance, kZeroDistance > squared ? 0.0f : std::sqrt(squared));
        if (call_game<int32_t>(kThresholdCheck, step) == 0) store<uint8_t>(player + kPlayerNearFlag, 1);
        store<uint32_t>(step + kStepChasing, 1);
    }
    store<uint32_t>(player + kPlayerTimer, kChaseTimer);
    call_game<void>(kChaseFollowUp, step);
    uint8_t subState = load<uint8_t>(step + kStepSubState);
    if (subState == 1) {
        subState = 2;
        store<uint8_t>(step + kStepSubState, subState);
    }
    return subState;
}

// Puts the step into the chase state: unless it already is in it and sub_0c09cb84 reports 0, the step state becomes
// 7, the chase step runs and the sub-state is cleared. Either way the player's AI state code becomes 7. Returns
// 964, the value the original leaves in r0.
int32_t enter_chase(uint32_t step) {
    GuestFrame frame(12);  // saved r13, return address and the player
    const uint32_t player = load<uint32_t>(step + kStepPlayer);  // read before the calls, as the original does
    if (load<uint8_t>(step + kStepState) != kStateChase || call_game<int32_t>(kThresholdCheck, step) != 0) {
        store<uint8_t>(step + kStepState, kStateChase);
        call_game<int32_t>(kChaseStep, step);
        store<uint8_t>(step + kStepSubState, 0);
    }
    store<uint8_t>(player + kPlayerStateCode, kStateChase);
    return static_cast<int32_t>(kPlayerStateCode);
}

namespace {

constexpr uint32_t kStepTrackIndex = 144;   // word: chosen track entry (or index)
constexpr uint32_t kStepTargetX = 160;      // float: target x of the step
constexpr uint32_t kStepTargetZ = 168;      // float: target z of the step
constexpr uint32_t kStepTargetSet = 56;     // word: 1 once the target has been handed to the player
constexpr uint32_t kStepSkipSecondPass = 12;  // signed byte: non-zero skips the second pass once one was found

constexpr uint32_t kContextWorld = 4;       // context word: world record
constexpr uint32_t kContextMatch = 8;       // context word: a record with a side word at +60
constexpr uint32_t kMatchSide = 60;
constexpr int32_t kAnySide = -2;
constexpr uint32_t kWorldTrackBase = 4;     // world word: base index of the event track
constexpr uint32_t kWorldActive = 24;       // world word: zero means "no candidates", the track index is cleared
constexpr uint32_t kWorldSide = 14516;      // world word compared with the subject's side byte
constexpr uint32_t kSubjectSide = 14;       // signed byte of the step's +0 record

constexpr uint32_t kCandidate = 0x0C0A2618;     // ai_follow_candidate(step, entries, kind, mode): < 0 when unusable
constexpr uint32_t kRefreshTarget = 0x0C0A2E9A; // ai_follow_refresh_target(step) (ai/follow_cost.cpp)
constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;  // ai_store_speed_level(step)
constexpr uint32_t kTrackPos = 0x0C071DB2;      // match_track_pos(world, index, out x, out z)

constexpr int32_t kNoCandidate = 511;
constexpr float kFollowLimit = 52.5f;
constexpr float kNearSquared = 0x1.70A3D4p+0f;  // game value 1.43999982 (about 1.2 squared)
constexpr float kFarSquared = 4.0f;
constexpr uint32_t kNearTrackOffset = 15, kFarTrackOffset = 20;

// Squared distance from the subject's position to the track point at `index`, written by match_track_pos into the
// two words of `out`.
float track_distance_squared(uint32_t world, uint32_t index, uint32_t out, uint32_t subject) {
    call_game<void>(kTrackPos, world, index, out, out + 4);
    const float dx = load<float>(out) - load<float>(subject + kPlayerX);
    const float dz = load<float>(out + 4) - load<float>(subject + kPlayerZ);
    return dx * dx + dz * dz;
}

}  // namespace

// Picks the smallest non-negative candidate index of ai_follow_candidate (first pass 6..0 with flag 1, second pass 4..0
// with flag 0, the second only when nothing was found or the skip byte is clear) and stores it at +144. Returns 1
// when a candidate was found (or the world has none to offer) and the step's target x is within 52.5 of the centre.
int32_t step_follow_ball(uint32_t step, uint32_t value, ContextPointer context) {
    GuestFrame frame(28);  // six saved registers and the return address
    const uint32_t subject = load<uint32_t>(step + kStepOther);
    if (load<int32_t>(load<uint32_t>(context.address + kContextMatch) + kMatchSide) != kAnySide) {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        if (load<int32_t>(world + kWorldSide) == load<int8_t>(subject + kSubjectSide)) return 0;
    }
    if (load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldActive) == 0) {
        store<uint32_t>(step + kStepTrackIndex, 0);
    } else {
        bool found = false;
        int32_t best = kNoCandidate;
        const auto scan = [&](int32_t first, uint32_t firstPass) {
            for (int32_t index = first; index >= 0; --index) {
                const int32_t candidate = call_game<int32_t>(kCandidate, step, index, value, firstPass);
                store<int32_t>(step + kStepTrackIndex, candidate);
                if (candidate < 0) continue;
                if (!found || candidate < best) best = candidate;
                found = true;
            }
        };
        scan(6, 1);
        if (!found || load<int8_t>(step + kStepSkipSecondPass) == 0) scan(4, 0);
        if (!found) return 0;
        store<int32_t>(step + kStepTrackIndex, best);
    }
    call_game<void>(kRefreshTarget, step);
    call_game<void>(kStoreSpeedLevel, step);
    return kFollowLimit > std::fabs(load<float>(step + kStepTargetX)) ? 1 : 0;
}

// Lane step: when the subject is near the event-track point 15 entries ahead (or failing that 20), the step's track
// index becomes the track base plus that offset, its target is refreshed and handed to the player, the player's
// timer restarts and the step is marked set. Returns 1 then, 0 when the subject is far from both points.
int32_t step_follow_lane(uint32_t step, ContextPointer context) {
    GuestFrame frame(28);  // four saved registers, return address and the track point x/z
    const uint32_t subject = load<uint32_t>(step + kStepOther);
    const uint32_t player = load<uint32_t>(step + kStepPlayer);
    uint32_t offset = kNearTrackOffset;
    if (track_distance_squared(load<uint32_t>(context.address + kContextWorld), offset, frame[0], subject) >
        kNearSquared) {
        offset = kFarTrackOffset;
        if (track_distance_squared(load<uint32_t>(context.address + kContextWorld), offset, frame[0], subject) >
            kFarSquared)
            return 0;
    }
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(step + kStepTrackIndex, load<uint32_t>(world + kWorldTrackBase) + offset);
    call_game<void>(kRefreshTarget, step);
    call_game<void>(kStoreSpeedLevel, step);
    call_game<void>(kSetTargetPos, player, 2, load<uint32_t>(player + kPlayerTargetCode),
                    load<float>(step + kStepTargetX), load<float>(step + kStepTargetZ));
    store<uint32_t>(player + kPlayerTimer, kChaseTimer);
    store<uint32_t>(step + kStepTargetSet, 1);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3FBC, ai_chase_step, game::player::chase_step)
VS2_GAME_FUNCTION(0x0C0A06A0, ai_enter_chase, game::player::enter_chase)
VS2_GAME_FUNCTION(0x0C0A252C, ai_step_follow_ball, game::player::step_follow_ball)
VS2_GAME_FUNCTION(0x0C0A3588, ai_step_follow_lane, game::player::step_follow_lane)
