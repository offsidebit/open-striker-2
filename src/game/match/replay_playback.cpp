// One frame of replay playback (replay_playback_step): while frames are left before the block limit it reads the next
// recorded frame at the playback rate (1/256 frames per tick, the fraction carried over); once the block is used up
// it either starts the next goal record (counter 0C29EC69) or reports the end. Each player's previous position
// (+1136..+1144) is carried to +1148..+1156 and his animation advanced at the rate.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCaptureMode = 0x0C29E168;        // u8 replay capture mode (5: playback)
constexpr uint32_t kWord29E154 = 0x0C29E154;         // u32 set to 61
constexpr uint32_t kRate = 0x0C29E120;               // s32 playback rate in 1/256 frames (replay.cpp: 256)
constexpr uint32_t kAppliedRate = 0x0C29E11C;        // s32 the rate of this tick
constexpr uint32_t kReadPosition = 0x0C29E124;       // s32 frame being played
constexpr uint32_t kOffset = 0x0C29E128;             // s32 read position - write position
constexpr uint32_t kFraction = 0x0C29E12C;           // s32 sub-frame fraction (0..255)
constexpr uint32_t kWritePosition = 0x0C29E130;
constexpr uint32_t kFrameLimit = 0x0C29E134;         // frames at or beyond it are not read
constexpr uint32_t kRecordsLeft = 0x0C29EC69;        // u8 goal records still to play
constexpr uint32_t kRecordIndex = 0x0C29E15A;        // u8 index of the goal record being played
constexpr uint32_t kRecordCount = 0x0C29E15B;        // s8
constexpr uint32_t kActionRate = 0x0C29DEAC;         // float per player (replay_slots.cpp)
constexpr uint32_t kOptionBits = 0x0C2DB4C9;         // u8, bit 5 keeps the goal-of-the-day points
constexpr uint32_t kScoreRaised = 0x0C349F17;        // u8 (goal_crossing.cpp)
constexpr uint32_t kRestartFlag = 0x0C29E16E;        // s8
constexpr uint32_t kGoalPoints = 0x0C2E4878;         // s32
constexpr uint32_t kGoalRecord = 0x0C29E1A0;         // the goal record; halfword +12 holds the points field
constexpr uint32_t kPointsField = 0x040C;            // bitfield: offset 4, width 12

constexpr uint32_t kRingAdvance = 0x0C071FAC;        // match_ring_advance(ring)
constexpr uint32_t kReadFrame = 0x0C0D09F8;          // replay_read_kind1_record(frame, fraction)
constexpr uint32_t kRestoreBall = 0x0C0D0BE0;        // replay_restore_ball(0, frame)
constexpr uint32_t kReadFrameB = 0x0C0D0EF6;         // replay_read_player_frame(frame, fraction)
constexpr uint32_t kApplyPlayers = 0x0C0D113C;       // match_replay_apply_players(0, frame)
constexpr uint32_t kReadFrameC = 0x0C0D1696;         // replay_read_kind3_record(frame, fraction)
constexpr uint32_t kRestorePositions = 0x0C0D18A4;   // replay_restore_positions(0, frame)
constexpr uint32_t kReadKind4 = 0x0C0D19EC;          // replay_read_kind4_record(frame, fraction)
constexpr uint32_t kResetPlayers = 0x0C0D1AC2;       // replay_reset_players(0, frame)
constexpr uint32_t kAddEvent = 0x0C0D0038;           // replay_start_goal_playback(restore, index, window)
constexpr uint32_t kInitSlot = 0x0C0D2AB8;           // player_init_goal_replay_slot(record)
constexpr uint32_t kAnimFrame = 0x0C0DA840;          // player_anim_frame(player)
constexpr uint32_t kClearToScore = 0x0C0ACD7C;       // goal_is_clear_to_score() -> 0 / 1
constexpr uint32_t kSaveBest = 0x0C120454;           // 0C120454()

constexpr uint32_t kPlayerTable = 196;               // context: the 22 player record pointers
constexpr uint32_t kPlayerBytes = 88;                // 22 words
constexpr uint32_t kPositionX = 1136, kPositionY = 1140, kPositionZ = 1144;
constexpr uint32_t kPreviousX = 1148, kPreviousY = 1152, kPreviousZ = 1156;
constexpr uint32_t kAnimRate = 1192;                 // player: float animation rate

}  // namespace

// replay_playback_step @0C0D0380. The players' positions are copied through three 22-float tables in the frame (z at
// +0, y at +88, x at +176), as in the original. Returns 1 when the playback ended without a further record, 0
// otherwise; the goal-of-the-day points are written into the goal record (and 0C120454 run) at the end of a replayed
// goal when bit 5 of 0C2DB4C9 allows it.
uint32_t replay_playback_step(ContextPointer context) {
    constexpr uint8_t kPlaybackMode = 5;
    constexpr uint32_t kWord29E154Value = 61;
    constexpr int16_t kStageLast = 15, kStateWord16Points = 11;
    constexpr float kRateUnit = 256.0f;
    constexpr uint8_t kPointsBit = 0x20;
    const MatchContext match(context);
    GuestFrame frame(296);    // six saved registers, fr15, pr and three 22-float tables
    const uint32_t savedZ = frame[0], savedY = frame[88], savedX = frame[176];
    store<uint8_t>(kCaptureMode, kPlaybackMode);
    store<uint32_t>(kWord29E154, kWord29E154Value);
    for (uint32_t offset = 0; offset < kPlayerBytes; offset += 4) {
        const uint32_t player = load<uint32_t>(context.address + kPlayerTable + offset);
        if (load<uint32_t>(player) == 0) continue;
        store<float>(savedX + offset, load<float>(player + kPositionX));
        store<float>(savedY + offset, load<float>(player + kPositionY));
        store<float>(savedZ + offset, load<float>(player + kPositionZ));
    }

    uint32_t ended;
    if (load<int32_t>(kReadPosition) < load<int32_t>(kFrameLimit)) {
        call_game(kRingAdvance, load<uint32_t>(context.address + 4));
        call_game(kReadFrame, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
        call_game(kRestoreBall, 0u, load<uint32_t>(kReadPosition));
        call_game(kReadFrameB, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
        call_game(kApplyPlayers, 0u, load<uint32_t>(kReadPosition));
        call_game(kReadFrameC, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
        call_game(kRestorePositions, 0u, load<uint32_t>(kReadPosition));
        call_game(kReadKind4, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
        call_game(kResetPlayers, 0u, load<uint32_t>(kReadPosition));
        // Advance by rate / 256 frames, keeping the fraction.
        const int32_t rate = load<int32_t>(kRate);
        store<int32_t>(kAppliedRate, rate);
        const int32_t sum = load<int32_t>(kFraction) + rate;
        store<int32_t>(kFraction, sum);
        store<int32_t>(kReadPosition, load<int32_t>(kReadPosition) + (sum >> 8));
        store<uint32_t>(kFraction, load<uint32_t>(kFraction) & 0xFF);
        store<int32_t>(kOffset, load<int32_t>(kReadPosition) - load<int32_t>(kWritePosition));
        ended = 0;
    } else {
        ended = 1;
        if (load<uint8_t>(kRecordsLeft) > 0) {
            ended = 0;
            store<int8_t>(kRecordsLeft, static_cast<int8_t>(load<int8_t>(kRecordsLeft) - 1));
            call_game(kAddEvent, 1u, static_cast<uint32_t>(load<uint8_t>(kRecordIndex)), 1u);
        }
        if (load<int16_t>(match.match_state() + 16) != kStageLast ||
            static_cast<int32_t>(load<uint8_t>(kRecordIndex)) != load<int8_t>(kRecordCount)) {
            call_game(kInitSlot, load<uint32_t>(context.address + 28));
        }
    }

    const float rate = static_cast<float>(load<int32_t>(kAppliedRate)) / kRateUnit;
    for (uint32_t offset = 0; offset < kPlayerBytes; offset += 4) {
        const uint32_t player = load<uint32_t>(context.address + kPlayerTable + offset);
        if (load<uint32_t>(player) == 0) continue;
        store<float>(player + kAnimRate, load<float>(kActionRate + offset) * rate);
        call_game(kAnimFrame, player);
        store<float>(player + kPreviousX, load<float>(savedX + offset));
        store<float>(player + kPreviousY, load<float>(savedY + offset));
        store<float>(player + kPreviousZ, load<float>(savedZ + offset));
    }

    if ((load<uint8_t>(kOptionBits) & kPointsBit) != 0 && (ended != 0 || load<int8_t>(kScoreRaised) != 0) &&
        call_game<uint32_t>(kClearToScore) == 0 && load<int32_t>(kGoalPoints) > 0 &&
        load<int16_t>(match.match_state() + 16) == kStateWord16Points && load<int8_t>(kRestartFlag) == 0) {
        const uint32_t points = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kGoalPoints)));
        bitfield_store_u16(kGoalRecord + 12, kPointsField, points);
        call_game(kSaveBest);
        ended = 0;
        store<uint32_t>(kGoalPoints, 0);
        store<uint8_t>(kScoreRaised, 0);
    }
    return ended;
}

// replay_start_goal_playback @0C0D0038: starts playing goal record `index`
// (0x78 bytes each from 0C29E1A0) in capture mode 4. `window` picks the frames
// played, relative to the record's capture start (0C29E170, u16 per record):
//
//     0       16 .. the record's length (u16 +0)
//     2       +6 .. +8;  3: +6 .. the length;  5: 112 ..;  6: 64 .. the length
//     1       the goal of the day being replayed (points equal to the day's
//             best, the +8 record's word +112 equal to 2 and no restart):
//             by the goal records still to play, the last 60 frames up to 20
//             before the second-to-last event, the 150 frames before the last
//             30, or 16 .. the last 30 (never before 16); otherwise +2 .. +4,
//             or 16 .. the length when that word is 3 or a restart is pending
//     other   the previous window
//
// It then resets the playback counters (fraction, rate 256), sets up the
// present players, reads the window's first frame of all four record kinds,
// restores the ball and the players when `restore` is set, marks the world's
// +14752 word unset, gives the two slots their +36 fields (in sub-states 11
// and 15 from the record's +16 fields, the scoring side's +255) and finds the
// first event at or after the start whose side matches the record's. Returns
// the record's (6, 5) field at +10, which the original leaves in r0.
uint32_t replay_start_goal_playback(ContextPointer context, uint32_t restore, uint32_t index, uint32_t window) {
    constexpr uint32_t kGoalRecordSize = 0x78;
    constexpr uint32_t kCaptureStarts = 0x0C29E170;      // u16 per goal record
    constexpr uint32_t kBestGoalPoints = 0x0C2E486C;     // s16
    constexpr uint32_t kCounterE140 = 0x0C29E140, kCounterE144 = 0x0C29E144;
    constexpr uint32_t kEventCursor = 0x0C29EC68;        // u8: event of the record being played
    constexpr uint32_t kFieldE169 = 0x0C29E169;          // u8
    constexpr uint32_t kSetupPlayer = 0x0C0DA3DC;        // player_pose_record_init(player)
    constexpr uint32_t kSetSlotField = 0x0C0AD2F4;       // match_set_slot_field_36(slot, value)
    constexpr uint32_t kRecordLength = 0, kRecordStart = 2, kRecordEnd = 4, kRecordStartB = 6, kRecordEndB = 8;
    constexpr uint32_t kRecordBits = 10;                 // s16 bitfields; the low byte's bits 0..4 count the events
    constexpr uint32_t kRecordSides = 16;                // word bitfields
    constexpr uint32_t kRecordEvents = 24, kEventSize = 12, kEventSide = 3;
    constexpr uint32_t kSideField = 0x0402, kFieldE169Packed = 0x0605;
    constexpr uint32_t kFirstSlotField = 0x0005, kSecondSlotField = 0x1005;
    constexpr uint32_t kRecord8Word112 = 112, kContext28Byte206 = 206;
    constexpr uint32_t kWorldWord14752 = 14752;
    constexpr int32_t kEarliest = 16;
    constexpr int32_t kScorerBonus = 255;
    constexpr uint8_t kPlaybackStarting = 4;
    constexpr int32_t kUnset = -2;
    constexpr int32_t kFullRate = 256;
    const MatchContext match(context);

    const SavedMacl savedMacl;
    // Saved r8..r13, pr, macl and a word holding `restore`.
    GuestFrame frame(36);
    store<uint32_t>(frame[0], restore);
    store<uint8_t>(kCaptureMode, kPlaybackStarting);
    store<uint8_t>(kRecordIndex, static_cast<uint8_t>(index));
    const uint32_t record = kGoalRecord + multiply_u16(kGoalRecordSize, load<uint8_t>(kRecordIndex));
    const auto field = [&](uint32_t offset) { return static_cast<int32_t>(load<uint16_t>(record + offset)); };
    const auto length = [&] { return field(kRecordLength); };
    const auto record8Word112 = [&] { return load<uint32_t>(load<uint32_t>(context.address + 8) + kRecord8Word112); };

    switch (window) {
        case 5:
            store<int32_t>(kReadPosition, 112);
            store<int32_t>(kFrameLimit, length());
            break;
        case 6:
            store<int32_t>(kReadPosition, 64);
            store<int32_t>(kFrameLimit, length());
            break;
        case 0:
            store<int32_t>(kReadPosition, kEarliest);
            store<int32_t>(kFrameLimit, length());
            break;
        case 2:
            store<int32_t>(kReadPosition, field(kRecordStartB));
            store<int32_t>(kFrameLimit, field(kRecordEndB));
            break;
        case 3:
            store<int32_t>(kReadPosition, field(kRecordStartB));
            store<int32_t>(kFrameLimit, length());
            break;
        case 1:
            if (load<int32_t>(kGoalPoints) == load<int16_t>(kBestGoalPoints) && record8Word112() == 2 &&
                load<int8_t>(kRestartFlag) == 0) {
                const int32_t lastButOne = (load<int8_t>(record + kRecordBits) & 0x1F) - 2;
                const uint32_t event = record + kRecordEvents + kEventSize * static_cast<uint32_t>(lastButOne);
                const uint32_t marker = load<uint32_t>(context.address + 0x1C) + kContext28Byte206;
                switch (load<uint8_t>(kRecordsLeft)) {
                    case 0: {
                        store<uint8_t>(marker, 2);
                        const int32_t start = load<int16_t>(event) - 20;
                        store<int32_t>(kReadPosition, start);
                        if (start > length() - 60) store<int32_t>(kReadPosition, length() - 60);
                        store<int32_t>(kFrameLimit, length());
                        break;
                    }
                    case 1:
                        store<uint8_t>(marker, 1);
                        store<int32_t>(kReadPosition, length() - 180);
                        store<int32_t>(kFrameLimit, length() - 30);
                        break;
                    case 2:
                        store<int32_t>(kReadPosition, kEarliest);
                        store<int32_t>(kFrameLimit, length() - 30);
                        break;
                    default: break;
                }
                if (!(load<int32_t>(kReadPosition) >= kEarliest)) store<int32_t>(kReadPosition, kEarliest);
            } else {
                store<int32_t>(kReadPosition, field(kRecordStart));
                store<int32_t>(kFrameLimit, field(kRecordEnd));
                if (record8Word112() == 3 || load<int8_t>(kRestartFlag) != 0) {
                    store<int32_t>(kReadPosition, kEarliest);
                    store<int32_t>(kFrameLimit, length());
                }
            }
            break;
        default: break;
    }

    // From record-relative frames to capture frames.
    store<int32_t>(kOffset, load<int32_t>(kReadPosition));
    store<uint32_t>(kWritePosition, load<uint16_t>(kCaptureStarts + 2 * load<uint8_t>(kRecordIndex)));
    store<uint32_t>(kReadPosition, load<uint32_t>(kReadPosition) + load<uint32_t>(kWritePosition));
    store<uint32_t>(kFrameLimit, load<uint32_t>(kFrameLimit) + load<uint32_t>(kWritePosition));
    store<uint32_t>(kCounterE144, 0);
    store<uint32_t>(kCounterE140, 0);
    store<uint32_t>(kFraction, 0);
    store<int32_t>(kRate, kFullRate);
    store<int32_t>(kAppliedRate, kFullRate);

    for (uint32_t offset = 0; offset < kPlayerBytes; offset += 4) {
        const uint32_t player = load<uint32_t>(context.address + kPlayerTable + offset);
        if (load<uint32_t>(player) != 0) call_game(kSetupPlayer, player);
    }
    call_game(kReadFrame, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
    call_game(kReadFrameB, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
    call_game(kReadFrameC, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
    call_game(kReadKind4, load<uint32_t>(kReadPosition), load<uint32_t>(kFraction));
    if (load<uint32_t>(frame[0]) != 0) {
        call_game(kRestoreBall, 1u, load<uint32_t>(kReadPosition));
        call_game(kApplyPlayers, 1u, load<uint32_t>(kReadPosition));
        call_game(kRestorePositions, 1u, load<uint32_t>(kReadPosition));
        call_game(kResetPlayers, 1u, load<uint32_t>(kReadPosition));
    }
    store<int32_t>(load<uint32_t>(context.address + 4) + kWorldWord14752, kUnset);

    const int16_t substate = load<int16_t>(match.match_state() + 0x10);
    if (substate == 11 || substate == 15) {
        const uint32_t sides = record + kRecordSides;
        if ((bitfield_extract_s16(record + kRecordBits, kSideField) & 0xFFFF) == 0) {
            call_game(kSetSlotField, 0u, bitfield_extract_u32(sides, kFirstSlotField) + kScorerBonus);
            call_game(kSetSlotField, 1u, bitfield_extract_u32(sides, kSecondSlotField));
        } else {
            call_game(kSetSlotField, 1u, bitfield_extract_u32(sides, kSecondSlotField) + kScorerBonus);
            call_game(kSetSlotField, 0u, bitfield_extract_u32(sides, kFirstSlotField));
        }
    } else {
        call_game(kSetSlotField, 1u, 0u);
        call_game(kSetSlotField, 0u, 0u);
    }

    store<uint8_t>(kEventCursor, 0);
    while (static_cast<int32_t>(load<uint8_t>(kEventCursor)) < (load<int8_t>(record + kRecordBits) & 0x1F)) {
        const uint32_t event = record + kRecordEvents + kEventSize * load<uint8_t>(kEventCursor);
        if (!(load<int32_t>(kOffset) >= load<int16_t>(event)) &&
            bitfield_extract_s16(record + kRecordBits, kSideField) ==
                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(event + kEventSide)))) {
            break;
        }
        store<uint8_t>(kEventCursor, static_cast<uint8_t>(load<int8_t>(kEventCursor) + 1));
    }
    const uint32_t lastField = bitfield_extract_s16(record + kRecordBits, kFieldE169Packed);
    store<uint8_t>(kFieldE169, static_cast<uint8_t>(lastField));
    return lastField;
}

// replay_goals_step: one frame of the goal replays after a match. Plays a frame (replay_playback_step); when that
// playback has ended, counts the goal record index 0C29E15A on and answers what 0C0D0706 answers for the new
// index (it looks for the next record to play); otherwise answers 0.
int32_t replay_goals_step(ContextPointer context) {
    constexpr uint32_t kPlaybackStep = 0x0C0D0380;      // replay_playback_step() -> non-zero once ended
    constexpr uint32_t kNextRecord = 0x0C0D0706;        // 0C0D0706(index)
    constexpr uint32_t kRecordIndex = 0x0C29E15A;       // u8 index of the goal record being replayed
    GuestFrame frame(4);    // saved pr
    if (call_game<uint32_t>(kPlaybackStep, context) == 0) return 0;
    const uint8_t index = static_cast<uint8_t>(load<int8_t>(kRecordIndex) + 1);
    store<uint8_t>(kRecordIndex, index);
    return call_game<int32_t>(kNextRecord, static_cast<uint32_t>(index));
}

// replay_play_next_goal_record: starts the replay of the first goal record from `first` on that the side being shown
// scored (the side test of prepare_goal_replays below). Answers 1 when there is none. Otherwise the teams are put on
// the ends they played when that record was stored (a word per record from 7 on at 0C285490, against the match
// state's switched-ends flag +84, match_switch_sides when they differ) and replay_start_goal_playback(1, index,
// window) starts it, window 3 for the last record to replay (0C29E15B) and 2 for the others; answers 0.
int32_t play_next_goal_record(int32_t first, ContextPointer context) {
    constexpr uint32_t kGoalRecordSize = 120;
    constexpr uint32_t kScoringSideField = 10, kScoringSideBits = 1026;
    constexpr uint32_t kGoalRecordCount = 0x0C29E159;   // u8
    constexpr uint32_t kLastReplay = 0x0C29E15B;        // s8 index of the last record to replay
    constexpr uint32_t kNotedSide = 0x0C25B785;         // s8
    constexpr uint32_t kStoredSwitched = 0x0C285490;    // u32 per goal record 7..10: 1 when stored on switched ends
    constexpr uint32_t kSwitchSides = 0x0C0BD6D4;       // match_switch_sides()
    constexpr uint32_t kStateMode = 0x08;               // match state: s16
    constexpr uint32_t kStateSwitched = 84;             // match state: u32 1 while the teams play on switched ends
    constexpr int32_t kFirstReplayRecord = 7;
    constexpr uint32_t kRestore = 1, kWindowLast = 3, kWindowOther = 2;
    const SavedMacl savedMacl;
    GuestFrame frame(16);   // saved r12, r13, pr and MACL
    const auto state = [&] { return MatchContext(context).match_state(); };
    const int32_t count = load<uint8_t>(kGoalRecordCount);
    int32_t index = first;
    for (; index < count; ++index) {
        const bool matchMode = load<int16_t>(state() + kStateMode) != 0;
        const uint32_t record = kGoalRecord + multiply_32(kGoalRecordSize, static_cast<uint32_t>(index));
        const uint32_t side = bitfield_extract_s16(record + kScoringSideField, kScoringSideBits);
        const int8_t shown = matchMode ? load<int8_t>(kNotedSide) : MatchRecord(context).current_slot();
        if (side == static_cast<uint32_t>(static_cast<int32_t>(shown))) break;
    }
    if (index >= count) return 1;
    const uint32_t window = index == load<int8_t>(kLastReplay) ? kWindowLast : kWindowOther;
    const uint32_t storedSwitched = kStoredSwitched + (static_cast<uint32_t>(index - kFirstReplayRecord) << 2);
    if (load<uint32_t>(state() + kStateSwitched) == 0 && load<uint32_t>(storedSwitched) != 0) {
        store<uint32_t>(state() + kStateSwitched, 1);
        call_game(kSwitchSides);
    }
    if (load<uint32_t>(state() + kStateSwitched) == 1 && load<uint32_t>(storedSwitched) == 0) {
        store<uint32_t>(state() + kStateSwitched, 0);
        call_game(kSwitchSides);
    }
    call_game(kAddEvent, kRestore, static_cast<uint32_t>(index), window);
    return 0;
}

// replay_prepare_goal_replays: prepares the goal replays after a match for the side being shown (the match record's
// current side, or with a match mode set (state +8) the side noted at 0C25B785). Counts that side's goals among records
// 7 and up (the scoring side is the bit field at +10 of each 120-byte goal record; the record count is the byte at
// 0C29E159) into 0C29E15C, then walks the replay index 0C29E15B down from the last record to 7: without a match
// mode it stops at the side's last goal; with one it counts the side's goals once more on the way down. Then the
// replays start from record 7 (0C0D0706, a tail call). MACL is saved and restored around the products.
void prepare_goal_replays(ContextPointer context) {
    constexpr uint32_t kStartReplays = 0x0C0D0706;      // 0C0D0706(index)
    constexpr uint32_t kGoalRecords = 0x0C29E1A0, kGoalRecordSize = 120;
    constexpr uint32_t kScoringSideField = 10, kScoringSideBits = 1026;
    constexpr uint32_t kRecordCount = 0x0C29E159;       // u8
    constexpr uint32_t kSideGoals = 0x0C29E15C;         // u8
    constexpr uint32_t kReplayIndex = 0x0C29E15B;       // s8
    constexpr uint32_t kNotedSide = 0x0C25B785;         // s8
    constexpr uint32_t kStateMode = 0x08;               // match state: s16
    constexpr int32_t kFirstReplayRecord = 7;
    const auto mode = [&] { return load<int16_t>(MatchContext(context).match_state() + kStateMode); };
    const auto scoring_side = [](uint32_t record) {
        return bitfield_extract_s16(record + kScoringSideField, kScoringSideBits);
    };
    const auto current_side = [&] {
        return static_cast<uint32_t>(static_cast<int32_t>(MatchRecord(context).current_slot()));
    };
    const auto noted_side = [] { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kNotedSide))); };
    const auto count_goal = [] { store<int8_t>(kSideGoals, static_cast<int8_t>(load<int8_t>(kSideGoals) + 1)); };
    {
        const SavedMacl savedMacl;
        // Saved r11..r13, pr and MACL.
        GuestFrame frame(20);
        store<uint8_t>(kSideGoals, 0);
        uint32_t record = kGoalRecords + kGoalRecordSize * kFirstReplayRecord;
        for (int32_t index = kFirstReplayRecord; index < static_cast<int32_t>(load<uint8_t>(kRecordCount));
             ++index, record += kGoalRecordSize) {
            if (mode() == 0) {
                if (scoring_side(record) == current_side()) count_goal();
            } else if (scoring_side(record) == noted_side()) {
                count_goal();
            }
        }
        store<int8_t>(kReplayIndex, static_cast<int8_t>(load<int8_t>(kRecordCount) - 1));
        while (load<int8_t>(kReplayIndex) >= kFirstReplayRecord) {
            const int32_t index = load<int8_t>(kReplayIndex);
            const uint32_t goal = kGoalRecords + static_cast<uint32_t>(multiply_s16(kGoalRecordSize, index));
            if (mode() == 0) {
                if (scoring_side(goal) == current_side()) break;
            } else if (scoring_side(goal) == noted_side()) {
                count_goal();
            }
            store<int8_t>(kReplayIndex, static_cast<int8_t>(load<int8_t>(kReplayIndex) - 1));
        }
    }
    tail_call_game(kStartReplays, static_cast<uint32_t>(kFirstReplayRecord));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D0380, replay_playback_step, game::match::replay_playback_step)
VS2_GAME_FUNCTION(0x0C0D0038, replay_start_goal_playback, game::match::replay_start_goal_playback)
VS2_GAME_FUNCTION(0x0C0D06E4, replay_goals_step, game::match::replay_goals_step)
VS2_GAME_FUNCTION(0x0C0D05DA, replay_prepare_goal_replays, game::match::prepare_goal_replays)
VS2_GAME_FUNCTION(0x0C0D0706, replay_play_next_goal_record, game::match::play_next_goal_record)
