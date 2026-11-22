// Follow step of an AI slot that latches onto queue B of the event ring (the ball's predicted path): from queue B's
// lead entry it walks forward to the first entry low enough to play (height at most 2.85) and takes it when the
// height is still at least 0.55, the point lies within the pitch length (|x| <= 52.5) and the player can reach it
// in time (ai_follow_point_within_budget); an entry the player cannot reach makes the walk go on.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {

// ai_follow_queue_b_try(step): returns 0 when nothing is taken; otherwise stores the entry's sequence number as the
// follow target, refreshes the target and the speed level, and returns bits 0x20/0x40 of player_classify_point for
// the new target point. The context (r14) is the match context: +4 the event ring, +0x4C the team records.
uint32_t follow_queue_b_try(uint32_t step, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;   // r9..r13, pr, MACL and 20 bytes of locals
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalLeadOut = 16;
    constexpr uint32_t kQueueBLead = 0x0C071C10;       // match_queue_b_lead(ring, offset, &out) -> entry - counter
    constexpr uint32_t kTypeRangeFlag = 0x0C067F9C;    // ai_type_range_flag(player) -> 0/1
    constexpr uint32_t kRatioRoundUp = 0x0C109E6A;     // ratio_round_up(a, b): a / b in whole units, rounded up
    constexpr uint32_t kEventGetXz = 0x0C070F2E;       // match_event_get_xz(ring, sequence, &x, &z)
    constexpr uint32_t kWithinBudget = 0x0C0A2888;     // ai_follow_point_within_budget(step, 1, frames, x, z)
    constexpr uint32_t kRefreshTarget = 0x0C0A2E9A;    // ai_follow_refresh_target(step)
    constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;  // ai_store_speed_level(step)
    constexpr uint32_t kClassifyPoint = 0x0C100564;    // player_classify_point(team, x, z) -> one flag bit

    // Step record, its player and its second record.
    constexpr uint32_t kStepPlayer = 0, kStepSecond = 4;
    constexpr uint32_t kStepFollowIndex = 144;              // word: the ring sequence number to follow
    constexpr uint32_t kStepTargetX = 160, kStepTargetZ = 168;
    constexpr uint32_t kSecondMotion = 628;                 // word: a record whose float +96 is the motion's end
    constexpr uint32_t kMotionEnd = 96;
    constexpr uint32_t kPlayerTime = 1184, kPlayerRate = 1192;   // floats
    constexpr uint32_t kPlayerTeam = 14;                    // s8
    constexpr uint32_t kContextRing = 4, kContextTeams = 76;
    // Event ring: sequence counter and 512 entries of 0x1C bytes from +0x98, the height at +0x0C.
    constexpr uint32_t kRingSequence = 4, kRingEntries = 0x98, kEntryBytes = 0x1C, kEntryHeight = 0x0C;
    constexpr uint32_t kSlotMask = 0x1FF;

    constexpr int32_t kLeadFrames = 20;       // frames always allowed before the player can start
    constexpr float kHighest = 0x1.6cccccp+1f;    // 2.85 (0x40366666)
    constexpr float kLowest = 0x1.199998p-1f;     // 0.55 as the game stores it (0x3F0CCCCC)
    constexpr float kHalfLength = 52.5f;
    constexpr uint32_t kClassifyMask = 0x60;

    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t player = load<uint32_t>(step + kStepPlayer);
    const uint32_t second = load<uint32_t>(step + kStepSecond);
    const int32_t lead = call_game<int32_t>(kQueueBLead, load<uint32_t>(context.address + kContextRing), 0u,
                                            frame[kLocalLeadOut]);
    if (lead < 0) return 0;

    const uint32_t ring = load<uint32_t>(context.address + kContextRing);
    const uint32_t sequenceNow = load<uint32_t>(ring + kRingSequence);
    uint32_t sequence = static_cast<uint32_t>(lead) + sequenceNow;
    // The first frame the player can be there: 20 frames from now, plus what is left of his current motion when
    // ai_type_range_flag says he is not free yet.
    uint32_t startFrame = sequenceNow + kLeadFrames;
    if (call_game<uint32_t>(kTypeRangeFlag, player) == 0) {
        const uint32_t motion = load<uint32_t>(second + kSecondMotion);
        startFrame += call_game<uint32_t>(kRatioRoundUp, load<float>(motion + kMotionEnd) -
                                                             load<float>(player + kPlayerTime),
                                          load<float>(player + kPlayerRate));
    }

    for (;;) {
        ++sequence;
        const uint32_t entry = load<uint32_t>(context.address + kContextRing) + kRingEntries +
                               kEntryBytes * (sequence & kSlotMask);
        const float height = load<float>(entry + kEntryHeight);
        if (height > kHighest) continue;
        if (kLowest > height) return 0;
        call_game(kEventGetXz, load<uint32_t>(context.address + kContextRing), sequence, frame[kLocalX],
                  frame[kLocalZ]);
        if (std::fabs(load<float>(frame[kLocalX])) > kHalfLength) return 0;
        if (call_game<uint32_t>(kWithinBudget, step, 1u, sequence - startFrame, load<float>(frame[kLocalX]),
                                load<float>(frame[kLocalZ])) != 0) {
            break;
        }
    }

    store<uint32_t>(step + kStepFollowIndex, sequence);
    call_game(kRefreshTarget, step);
    call_game(kStoreSpeedLevel, step);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
    const uint32_t side =
        call_game<uint32_t>(kClassifyPoint, team, load<float>(step + kStepTargetX), load<float>(step + kStepTargetZ));
    return side & kClassifyMask;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A240C, ai_follow_queue_b_try, game::player::follow_queue_b_try)
