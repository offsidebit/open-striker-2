// The intercept kept in an AI state record. While the record is active (+113) its stored candidate (+224, the
// 52-byte record ai_intercept_test and ai_point_target_test fill) is re-tested every frame and dropped when it no
// longer holds; while it is idle the AI looks for a new intercept at the record's time (+328) and activates it; a
// latched record (+112) is released once its message is in range of the tracked point. Each pass ends by updating
// the per-side flags (+16) of the context's +40 record. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInterceptTest = 0x0C065874;      // ai_intercept_test(player, time, pair, candidate, rate)
constexpr uint32_t kPointTargetTest = 0x0C065A38;    // ai_point_target_test(player, candidate, time, rate)
constexpr uint32_t kStateCodeCheck = 0x0C06D2E4;     // ai_state_code_check(record, player) -> 1 to halve the aim
constexpr uint32_t kClearStateBlock = 0x0C0657DC;    // player_clear_state_block(block): zeroes 13 words
constexpr uint32_t kProbePose = 0x0C0DA884;          // player_probe_pose(player, pose, frame)
constexpr uint32_t kTrackPosition = 0x0C071DB2;      // match_track_pos(world, sample, &x, &z) -> 1 when found
constexpr uint32_t kMessageInRange = 0x0C067B0E;     // ai_message_in_range(record, player, point, message)
constexpr uint32_t kResetOnStateEntry = 0x0C070378;  // ai_reset_on_state_entry(record, player, mode)

constexpr uint32_t kPairPoses = 0x0C192768;          // word per pair number: the pose probed for it
constexpr uint32_t kPairAnchors = 0x0C192724;        // word per pair number: anchor index in the placed record

// Words of the match context and fields of the records they point to.
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextState = 8;
constexpr uint32_t kContextSides = 40;               // record of per-side flags (+16) and words (+320)
constexpr uint32_t kContextPlaced = 296;             // the placed record: 64-byte anchors from +1920
constexpr uint32_t kSidesFlag = 16;                // s8 per side
constexpr uint32_t kSidesKeep = 320;                 // word per side: non-zero drops a failed point target
constexpr uint32_t kPlacedAnchors = 1920, kAnchorSize = 64, kAnchorX = 52;
constexpr uint32_t kWorldReferenceA = 14488;         // word: record whose float +12 is an x reference
constexpr uint32_t kWorldReferenceB = 14492;         // word: the same for the other reference
constexpr uint32_t kReferenceX = 12;
constexpr uint32_t kWorldLastTouch = 14496;          // word
constexpr uint32_t kWorldHold = 14680;               // s8: non-zero keeps a latched record
constexpr uint32_t kStateHolder = 188;               // word: a side, -2 for none
constexpr uint32_t kStateHolderB = 192;              // word: a second side
constexpr uint32_t kStateLatchSide = 60;             // word: side whose latched records stay
constexpr uint32_t kStateLooseSide = 224;            // word: the side that counts while +188 is -2

// The player and his AI record.
constexpr uint32_t kPlayerSide = 12;                 // s8
constexpr uint32_t kPlayerFlag13 = 13;               // s8: zero lets kinds 77..79 keep their state
constexpr uint32_t kPlayerFrame = 1184;              // float: animation frame
constexpr uint32_t kPlayerFrameRate = 1192;          // float
constexpr uint32_t kPlayerAi = 3328;                 // word: AI record
constexpr uint32_t kAiFloat148 = 148, kAiFloat152 = 152;

// The AI state record.
constexpr uint32_t kRecordEntry = 0;                 // word: entry (id word +0, mode byte +24)
constexpr uint32_t kRecordLatchEntry = 4;            // word: entry of a latched record (mode byte +24)
constexpr uint32_t kRecordByte45 = 45;
constexpr uint32_t kRecordLastTouch = 108;           // word: the world's last touch when the intercept was made
constexpr uint32_t kRecordLatched = 112;             // s8
constexpr uint32_t kRecordActive = 113;              // s8
constexpr uint32_t kRecordByte114 = 114, kRecordDropped = 115;
constexpr uint32_t kRecordKind = 138;                // u8
constexpr uint32_t kRecordByte197 = 197;             // u8: 4 keeps a latched record
constexpr uint32_t kRecordMessage = 208;             // message record (u8 +0 = 1 while pending)
constexpr uint32_t kRecordCandidate = 224;           // the stored candidate (kCandidateBytes)
constexpr uint32_t kRecordTime = 328;                // float
constexpr uint32_t kRecordPair = 332;                // word: pair number

// The candidate record (52 bytes).
constexpr uint32_t kCandidateBytes = 52;
constexpr uint32_t kCandidateSample = 0;             // word: track sample
constexpr uint32_t kCandidateUsable = 4;             // byte
constexpr uint32_t kCandidateDirection = 8;          // two floats
constexpr uint32_t kCandidateHeight = 24;            // float
constexpr uint32_t kCandidatePoint = 28;             // three floats
constexpr uint32_t kCandidateLead = 48;              // word

constexpr uint32_t kEntryMode = 24;                  // u8 of an entry
constexpr int32_t kEntryIdAlwaysCompare = 397;
constexpr uint8_t kEntryModeIntercept = 1, kEntryModePoint = 2;
constexpr uint8_t kKindLowFirst = 77, kKindLowLast = 79;
constexpr int32_t kRolePairA = 16, kRolePairB = 12;   // pairs that intercept without the reference test
constexpr int32_t kNoHolder = -2;
constexpr uint8_t kKindKeepLatch = 4;
constexpr float kHalf = 0.5f;

// Locals of the original frame (the callees write the candidate and the track point there).
constexpr uint32_t kLocalReferenceB = 0, kLocalReferenceA = 4, kLocalPlaced = 8, kLocalPairOffset = 12;
constexpr uint32_t kLocalCandidate = 16;
constexpr uint32_t kLocalTrackX = 56, kLocalTrackZ = 64;

// Distance from the reference x to `x`, measured on the reference's side: the plain difference when it is not
// negative, else the difference from the mirrored reference.
float reference_gap(float reference, float x) {
    const float gap = reference - x;
    if (0.0f > gap) return -reference - x;
    return gap;
}

void set_side_flag(uint32_t ctx, uint32_t player, uint8_t value) {
    const int32_t side = load<int8_t>(player + kPlayerSide);
    store<uint8_t>(load<uint32_t>(ctx + kContextSides) + kSidesFlag + static_cast<uint32_t>(side), value);
}

// An idle record of `player` looks for a new intercept at its time; on success the record becomes active with the
// found candidate and goes through the state-entry reset.
void start_intercept(uint32_t record, uint32_t player, uint32_t ctx, const GuestFrame& frame) {
    if (load<int8_t>(player + kPlayerFlag13) == 0 && load<uint8_t>(record + kRecordKind) >= kKindLowFirst &&
        !(load<uint8_t>(record + kRecordKind) > kKindLowLast)) {
        return;
    }
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t entry = load<uint32_t>(record + kRecordEntry);
    const float time = load<float>(record + kRecordTime);
    if (load<uint8_t>(entry + kEntryMode) != kEntryModeIntercept) return;
    if (load<float>(player + kPlayerFrame) > time) return;
    if (!(load<float>(ai + kAiFloat152) > load<float>(ai + kAiFloat148)) &&
        load<int32_t>(entry) != kEntryIdAlwaysCompare) {
        return;
    }

    const int32_t pair = load<int32_t>(record + kRecordPair);
    bool search = pair == kRolePairA || pair == kRolePairB;
    if (!search) {
        // The x of the pair's anchor in the placed record after probing the pair's pose, against the two world
        // references: searched when it is farther from the second and outside both.
        store<uint32_t>(frame[kLocalPlaced], load<uint32_t>(ctx + kContextPlaced));
        store<uint32_t>(frame[kLocalPairOffset], 4 * static_cast<uint32_t>(pair));
        call_game<void>(kProbePose, player, load<uint32_t>(kPairPoses + 4 * static_cast<uint32_t>(pair)), time);
        const uint32_t anchorIndex = load<uint32_t>(kPairAnchors + load<uint32_t>(frame[kLocalPairOffset]));
        const uint32_t anchor = load<uint32_t>(frame[kLocalPlaced]) + kPlacedAnchors + kAnchorSize * anchorIndex;
        const float x = load<float>(anchor + kAnchorX);
        const uint32_t world = load<uint32_t>(ctx + kContextWorld);
        const uint32_t referenceA = load<uint32_t>(world + kWorldReferenceA);
        store<uint32_t>(frame[kLocalReferenceA], referenceA);
        const float ax = load<float>(referenceA + kReferenceX);
        const float gapA = reference_gap(ax, x);
        const uint32_t referenceB = load<uint32_t>(world + kWorldReferenceB);
        store<uint32_t>(frame[kLocalReferenceB], referenceB);
        const float bx = load<float>(referenceB + kReferenceX);
        const float gapB = reference_gap(bx, x);
        if (gapB > gapA) search = (ax > x && bx > x) || (x > ax && x > bx);
    }
    if (!search) return;
    const uint32_t localCandidate = frame[kLocalCandidate];
    if (call_game<int32_t>(kInterceptTest, player, time, static_cast<uint32_t>(pair), localCandidate,
                           load<float>(player + kPlayerFrameRate)) != 1) {
        return;
    }
    store<uint8_t>(record + kRecordActive, 1);
    copy_struct_words(record + kRecordCandidate, localCandidate, kCandidateBytes);
    store<uint8_t>(record + kRecordByte45, 0);
    call_game<void>(kResetOnStateEntry, record, player, 0u);
}

}  // namespace

// ai_refresh_intercept @0C06CEEC: the per-frame upkeep of the intercept held by `record` (an AI state record of `player`),
// as summarised at the top of the file. An active intercept-mode entry keeps its candidate while the player's frame
// has not passed the record's time and ai_intercept_test still accepts it (its aim halved when the state codes say
// so); a failed test drops it unless the world's last touch is the one it was made for. A point-mode entry is
// refreshed from ai_point_target_test, or dropped. An idle record looks for an intercept when the AI's +152 is
// above its +148 (or the entry is id 397) and the pair's anchor lies outside both world references (always for
// pairs 16 and 12).
void ai_refresh_intercept(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Six saved registers, a saved float, the return address and 68 bytes of locals (see kLocal*).
    GuestFrame frame(100);
    const uint32_t localCandidate = frame[kLocalCandidate];

    const auto drop_candidate = [&](uint32_t flagOffset) {
        store<uint8_t>(record + flagOffset, 0);
        call_game<void>(kClearStateBlock, record + kRecordCandidate);
    };

    if (load<int8_t>(record + kRecordActive) == 1) {
        const uint8_t mode = load<uint8_t>(load<uint32_t>(record + kRecordEntry) + kEntryMode);
        if (mode == kEntryModeIntercept) {
            int32_t accepted = 0;
            if (!(load<float>(player + kPlayerFrame) > load<float>(record + kRecordTime))) {
                accepted = call_game<int32_t>(kInterceptTest, player, load<float>(record + kRecordTime),
                                              load<uint32_t>(record + kRecordPair), record + kRecordCandidate,
                                              load<float>(player + kPlayerFrameRate));
                if (call_game<int32_t>(kStateCodeCheck, record, player) == 1) {
                    const uint32_t direction = record + kRecordCandidate + kCandidateDirection;
                    store<float>(direction, load<float>(direction) * kHalf);
                    store<float>(direction + 4, load<float>(direction + 4) * kHalf);
                }
            }
            const uint32_t lastTouch = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldLastTouch);
            if (load<uint32_t>(record + kRecordLastTouch) != lastTouch) {
                if (accepted == 1) {
                    store<uint32_t>(record + kRecordLastTouch,
                                    load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldLastTouch));
                } else {
                    store<uint8_t>(record + kRecordDropped, 1);
                    store<uint8_t>(record + kRecordByte114, 0);
                    store<uint8_t>(record + kRecordActive, 0);
                    drop_candidate(kRecordLatched);
                }
            }
        } else if (mode == kEntryModePoint) {
            const float time = load<float>(record + kRecordTime);
            bool keep = false;
            if (!(load<float>(player + kPlayerFrame) > time)) {
                keep = call_game<int32_t>(kPointTargetTest, player, localCandidate, time,
                                          load<float>(player + kPlayerFrameRate)) == 1;
                if (!keep) {
                    const int32_t side = load<int8_t>(player + kPlayerSide);
                    keep = load<uint32_t>(load<uint32_t>(ctx + kContextSides) + kSidesKeep +
                                          4 * static_cast<uint32_t>(side)) == 0;
                }
            }
            if (keep) {
                const uint32_t stored = record + kRecordCandidate;
                store<uint32_t>(stored + kCandidateSample, load<uint32_t>(localCandidate + kCandidateSample));
                store<int8_t>(stored + kCandidateUsable, load<int8_t>(localCandidate + kCandidateUsable));
                for (const uint32_t offset : {kCandidateDirection, kCandidateDirection + 4, kCandidateHeight,
                                              kCandidatePoint, kCandidatePoint + 4, kCandidatePoint + 8}) {
                    store<uint32_t>(stored + offset, load<uint32_t>(localCandidate + offset));   // float bits
                }
                store<uint32_t>(stored + kCandidateLead, load<uint32_t>(localCandidate + kCandidateLead));
            } else {
                drop_candidate(kRecordActive);
            }
        }
    } else if (load<int8_t>(record + kRecordLatched) == 0) {
        start_intercept(record, player, ctx, frame);
    } else {
        // A latched record waits for its message: released once the message is in range of the tracked point.
        const uint32_t trackX = frame[kLocalTrackX];
        const bool release =
            load<uint8_t>(record + kRecordMessage) == 1 &&
            load<uint8_t>(load<uint32_t>(record + kRecordLatchEntry) + kEntryMode) == 1 &&
            load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateLatchSide) !=
                load<int8_t>(player + kPlayerSide) &&
            load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldHold) == 0 &&
            load<uint8_t>(record + kRecordByte197) != kKindKeepLatch &&
            call_game<int32_t>(kTrackPosition, load<uint32_t>(ctx + kContextWorld),
                               load<uint32_t>(record + kRecordCandidate), trackX, frame[kLocalTrackZ]) == 1 &&
            call_game<int32_t>(kMessageInRange, record, player, trackX, record + kRecordMessage) == 1;
        if (release) {
            store<uint8_t>(record + kRecordByte114, 0);
            store<uint8_t>(record + kRecordActive, 0);
            drop_candidate(kRecordLatched);
            call_game<void>(kResetOnStateEntry, record, player, 0u);
        }
    }

    // The side's flag is set when it is one of the two side words, or - with no side in +188 - the side in +224.
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t state = load<uint32_t>(ctx + kContextState);
    if (load<int32_t>(state + kStateHolder) == kNoHolder) {
        const uint32_t sideFlags = load<uint32_t>(ctx + kContextSides) + kSidesFlag;
        const bool isLoose = load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateLooseSide) == side;
        if (load<int8_t>(sideFlags + static_cast<uint32_t>(side)) == 0) {
            if (isLoose) set_side_flag(ctx, player, 1);
        } else if (!isLoose) {
            set_side_flag(ctx, player, 0);
        }
    } else if (load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateHolder) == side ||
               load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateHolderB) == side) {
        set_side_flag(ctx, player, 1);
    } else {
        set_side_flag(ctx, player, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06CEEC, ai_refresh_intercept, game::player::ai_refresh_intercept)
