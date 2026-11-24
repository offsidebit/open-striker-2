// The plain goal record: the goal-replay record (goal record 0 at 0C29E1A0) built for a goal that is not evaluated -
// match_goal_step uses it instead of replay_build_goal_record outside the goal stage or when the latch 0C29E16E is 1.
//
// It shares the first steps of replay_build_goal_record (replay_goal_record.cpp): the capture ring is rotated when the
// capture has wrapped, and the header and the per-side settings are written the same way. Then, instead of collecting
// the ball touches, it sets the event count to 8, starts the goal playback, reads every captured frame back once,
// clears the goal flags and points, picks camera shot 54 and sets the replay start (+2) to 16 frames.
//
// On the way it scans the record's events for the earliest build-up start (120 frames before a flagged event, or
// before a pass between two players of the scoring team) but never stores the result: the start stays 16.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

// Game functions called.
constexpr uint32_t kRecordAddress = 0x0C0D1B8C;       // replay_record_address(kind, frame)
constexpr uint32_t kStartGoalPlayback = 0x0C0D0038;   // replay_start_goal_playback(restore, index, window)
constexpr uint32_t kReadBallFrame = 0x0C0D09F8;       // replay_read_kind1_record(frame, fraction)
constexpr uint32_t kReadPlayerFrame = 0x0C0D0EF6;     // replay_read_player_frame(frame, fraction)
constexpr uint32_t kReadPlayersFrame = 0x0C0D1696;    // replay_read_kind3_record(frame, fraction)
constexpr uint32_t kReadKind4Frame = 0x0C0D19EC;      // replay_read_kind4_record(frame)

// The capture ring (frame numbers, s32).
constexpr uint32_t kWritePosition = 0x0C29E130;
constexpr uint32_t kFrameLimit = 0x0C29E134;
constexpr uint32_t kRingStart = 0x0C29E138, kRingEnd = 0x0C29E13C;
constexpr uint32_t kWrapped = 0x0C29E158;            // s8: the capture has wrapped to the ring's start
constexpr uint32_t kCaptureMode = 0x0C29E168;        // s8
constexpr int8_t kBuildingRecord = 3;
constexpr int32_t kFramesPerBlock = 16;
constexpr uint32_t kBlockKind = 0;                   // replay_record_address kind 0: the block itself
constexpr uint32_t kBlockWords = 192;                // 0x300 bytes

// Goal evaluation results, cleared here.
constexpr uint32_t kGoalPoints = 0x0C2E4878;         // s32
constexpr uint32_t kGoalFlags = 0x0C2E4734;          // u8

// Other globals.
constexpr uint32_t kSideWords = 0x0C2C023C;          // u32 per side
constexpr uint32_t kSpecialTeamMode = 0x0C2C0244;    // u32: 1 gives team 37's side word 2
constexpr int8_t kSpecialTeam = 37;

// Match context and its records.
constexpr uint32_t kPlayBlock = 8, kPlaySlot = 176;
constexpr uint32_t kMatchRecord = 12;
constexpr uint32_t kCamera = 28, kShotCode = 206;
constexpr uint32_t kVenue = 32;                      // pointer to a byte
constexpr uint32_t kHud = 36, kHudWord = 168;

// Goal record layout.
constexpr uint32_t kGoalRecord = 0x0C29E1A0;
constexpr uint32_t kStart = 2;                       // u16 frames
constexpr uint32_t kCodes = 10;                      // halfword of bitfields; byte +10 bits 0..4: the event count
constexpr uint32_t kSettings = 16, kHudCopy = 20;
constexpr uint32_t kEvents = 24, kEventSize = 12;

// Bitfields (offset of the field from the top in bits 8..15, width in bits 0..7).
constexpr uint32_t kScoringSideField = 0x0402;       // halfword +10, bits 10..11
constexpr uint32_t kPlaySlotField = 0x0605;          // halfword +10, bits 5..9
constexpr uint32_t kVenueField = 0x0004;             // halfword +10, bits 12..15

constexpr uint8_t kPlainEventCount = 8;
constexpr uint8_t kPlainShot = 54;
constexpr int16_t kPlainStart = 16;
constexpr int16_t kActionLimit = 928;
constexpr int32_t kPlayersPerTeam = 11;
constexpr int32_t kBuildUpLead = 120;                // frames before the event the build-up would start

// Loop heads of the original (its interrupt safe points).
constexpr uint32_t kTurnLoop = 0x0C0CE3DE, kKeepCopyLoop = 0x0C0CE3EC;
constexpr uint32_t kShiftLoop = 0x0C0CE41C, kShiftCopyLoop = 0x0C0CE448;
constexpr uint32_t kRestoreCopyLoop = 0x0C0CE478;
constexpr uint32_t kFrameLoop = 0x0C0CE65C, kEventLoop = 0x0C0CE6BE;

void mask_byte(uint32_t address, uint8_t keep, uint8_t set) {
    store<uint8_t>(address, static_cast<uint8_t>((load<int8_t>(address) & keep) | set));
}

uint32_t sign_extend(int32_t value) { return static_cast<uint32_t>(value); }
int32_t word(uint32_t address) { return load<int32_t>(address); }
int32_t frame_difference(uint32_t a, uint32_t b) { return static_cast<int32_t>(load<uint32_t>(a) - load<uint32_t>(b)); }

// One 16-frame block of the capture ring copied word by word, first to last, as the original's inline loop does.
void copy_block(uint32_t destination, uint32_t source, uint32_t loopHead) {
    for (uint32_t i = 0;;) {
        store<uint32_t>(destination + 4 * i, load<uint32_t>(source + 4 * i));
        if (++i == kBlockWords) break;
        loop_back_edge(loopHead);
    }
}

uint32_t block_address(uint32_t frame) { return call_game<uint32_t>(kRecordAddress, kBlockKind, frame); }
uint32_t block_frame(int32_t block) {
    return static_cast<uint32_t>(kFramesPerBlock) * static_cast<uint32_t>(block) + load<uint32_t>(kRingStart);
}

// One event of a goal record (replay_goal_record.cpp has the full layout).
class GoalEvent : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int16_t frame() const { return load<int16_t>(at(0)); }
    int8_t player() const { return load<int8_t>(at(2)); }     // slot 0..21 (team = slot / 11)
    int16_t action() const { return load<int16_t>(at(4)); }
    bool flag_6() const { return (load<int8_t>(at(8)) & 0x40) != 0; }
};

class PlainGoalRecordBuilder {
public:
    PlainGoalRecordBuilder(uint32_t context, const GuestFrame& frame)
        : context_(context), frame_(frame), record_(kGoalRecord) {}

    int32_t build() const {
        store<int8_t>(kCaptureMode, kBuildingRecord);
        if (load<int8_t>(kWrapped) != 0) rotate_capture_ring();
        write_header();
        call_game(kStartGoalPlayback, 0u, 0u, 0u);
        read_back_frames();
        store<uint8_t>(kGoalFlags, 0);
        store<uint32_t>(kGoalPoints, 0);
        store<uint8_t>(load<uint32_t>(context_ + kCamera) + kShotCode, kPlainShot);
        earliest_build_up_start();   // computed and dropped, as in the original
        store<int16_t>(record_ + kStart, kPlainStart);
        return kPlainStart;
    }

private:
    // ---- the capture ring, as replay_build_goal_record rotates it: each turn keeps the first block aside (in the
    // frame's buffer at +8), moves every other block down one place and puts the kept block last, once per whole
    // block before the write position; then the frame limit is rebased and writing starts at 0. The turn counter
    // lives in the frame's word +0 and the block being moved in its word +4, as in the original.
    void rotate_capture_ring() const {
        const uint32_t turn = frame_[0], movedBlock = frame_[4], kept = frame_[8];
        store<int32_t>(turn, 0);
        while (load<int32_t>(turn) < game_div(frame_difference(kWritePosition, kRingStart), kFramesPerBlock)) {
            loop_back_edge(kTurnLoop);
            copy_block(kept, block_address(word(kRingStart)), kKeepCopyLoop);
            for (int32_t block = 1; block < game_div(frame_difference(kRingEnd, kRingStart), kFramesPerBlock);
                 ++block) {
                loop_back_edge(kShiftLoop);
                store<uint32_t>(movedBlock, block_address(block_frame(block)));
                const uint32_t to = block_address(block_frame(block - 1));
                copy_block(to, load<uint32_t>(movedBlock), kShiftCopyLoop);
            }
            copy_block(block_address(load<uint32_t>(kRingEnd) - 16), kept, kRestoreCopyLoop);
            store<int32_t>(turn, load<int32_t>(turn) + 1);
        }
        const uint32_t writePosition = load<uint32_t>(kWritePosition);
        if (static_cast<int32_t>(load<uint32_t>(kFrameLimit) - writePosition) < word(kRingStart)) {
            store<uint32_t>(kFrameLimit, load<uint32_t>(kFrameLimit) - writePosition + load<uint32_t>(kRingEnd));
        } else {
            store<uint32_t>(kFrameLimit, load<uint32_t>(kFrameLimit) - writePosition);
        }
        store<uint32_t>(kWritePosition, 0);
    }

    // ---- the header: length, play slot, the per-side settings, venue, the HUD word, and the event count 8.
    void write_header() const {
        store<uint16_t>(record_, static_cast<uint16_t>(load<int16_t>(kFrameLimit) - load<uint32_t>(kRingStart)));
        bitfield_store_u16(record_ + kCodes, kPlaySlotField,
                           sign_extend(load<int16_t>(load<uint32_t>(context_ + kPlayBlock) + kPlaySlot)));
        write_side_settings();
        mark_special_team_sides();
        bitfield_store_u16(record_ + kCodes, kVenueField, load<uint8_t>(load<uint32_t>(context_ + kVenue)));
        store<uint32_t>(record_ + kHudCopy, load<uint32_t>(load<uint32_t>(context_ + kHud) + kHudWord));
        mask_byte(record_ + kCodes, 0xE0, kPlainEventCount);
    }

    // The settings word +16, per side (side 0 in the high half) from the side's block of the match record (blocks
    // 36 bytes apart): a five-bit code (+7), the team (+1, six bits), a flag (+0), the side word (two bits), a flag
    // word (+25) and a flag (+5).
    void write_side_settings() const {
        const uint32_t settings = record_ + kSettings;
        for (uint32_t side = 0; side < 2; ++side) {
            const uint32_t half = 0x1000 * side;   // the fields' offsets, 16 bits lower for side 1
            const auto side_field = [this, side](uint32_t offset) { return match_record() + 36 * side + offset; };
            bitfield_store_u32(settings, 0x0005 + half, load<uint8_t>(side_field(50)));
            bitfield_store_u32(settings, 0x0506 + half, sign_extend(load<int8_t>(side_field(44))));
            bitfield_store_u32(settings, 0x0D01 + half, sign_extend(load<int8_t>(side_field(43))));
            bitfield_store_u32(settings, 0x0B02 + half, load<uint32_t>(kSideWords + 4 * side));
            bitfield_store_u32(settings, 0x0E01 + half, load<uint32_t>(side_field(68)));
            bitfield_store_u32(settings, 0x0F01 + half, sign_extend(load<int8_t>(side_field(48))));
        }
    }

    // In the special team mode a side playing team 37 gets side word 2 (bits 3..4 of byte +18 for side 0, of byte
    // +16 for side 1).
    void mark_special_team_sides() const {
        if (load<uint32_t>(kSpecialTeamMode) != 1) return;
        for (uint32_t side = 0; side < 2; ++side) {
            if (load<int8_t>(match_record() + 36 * side + 44) == kSpecialTeam) {
                mask_byte(record_ + 18 - 2 * side, 0xE7, 0x10);
            }
        }
    }

    // ---- every captured frame after the first block, read back once (ball, player, kind-3 and kind-4 records).
    void read_back_frames() const {
        for (uint32_t cursor = load<uint32_t>(kRingStart) + kFramesPerBlock;
             static_cast<int32_t>(cursor) < static_cast<int32_t>(load<uint16_t>(record_) + load<uint32_t>(kRingStart));
             ++cursor) {
            loop_back_edge(kFrameLoop);
            call_game(kReadBallFrame, cursor, 0u);
            call_game(kReadPlayerFrame, cursor, 0u);
            call_game(kReadPlayersFrame, cursor, 0u);
            call_game(kReadKind4Frame, cursor, 0u);
        }
    }

    // ---- the build-up start the original computes from the events but never stores (it stays in r6): 16, lowered
    // to 120 frames before an event `previous` when the event after it is flagged (flag 6) or when the two are a pass
    // between different players of the scoring team. Quirks kept: the action range test (0..928) reads the action
    // of the event looked at before (the event count - 2 on the first turn), and the flag test uses the `previous`
    // of the last turn that got past the range test (event 0 until then). The player byte goes through the frame's
    // word +0 as in the original.
    int32_t earliest_build_up_start() const {
        int32_t start = kPlainStart;
        uint32_t looked = event_address(event_count() - 2);
        uint32_t previous = event_address(0);
        for (int32_t index = 0; index < event_count() - 1; ++index) {
            loop_back_edge(kEventLoop);
            const int16_t action = GoalEvent(looked).action();
            looked = event_address(index);
            if (action < 0 || action > kActionLimit) continue;
            if (GoalEvent(looked).flag_6() && index != 0) start = lowered_start(start, previous);
            if (index <= 0) continue;
            previous = event_address(index - 1);
            store<int8_t>(frame_[0], GoalEvent(looked).player());
            const int8_t player = load<int8_t>(frame_[0]);
            const int32_t team = game_div(player, kPlayersPerTeam);
            const int8_t previousPlayer = GoalEvent(previous).player();
            if (team != game_div(previousPlayer, kPlayersPerTeam)) continue;
            if (previousPlayer == player) continue;
            if (static_cast<uint32_t>(team) != bitfield_extract_s16(record_ + kCodes, kScoringSideField)) continue;
            start = lowered_start(start, previous);
        }
        return start;
    }

    // `start` lowered to 120 frames before `event` (compared as a 16-bit value, kept whole as the original does).
    static int32_t lowered_start(int32_t start, uint32_t event) {
        const int32_t lead = GoalEvent(event).frame() - kBuildUpLead;
        return static_cast<int16_t>(start) > lead ? lead : start;
    }

    int32_t event_count() const { return load<int8_t>(record_ + kCodes) & 0x1F; }
    uint32_t event_address(int32_t index) const {
        return record_ + kEvents + kEventSize * static_cast<uint32_t>(index);
    }
    uint32_t match_record() const { return load<uint32_t>(context_ + kMatchRecord); }

    const uint32_t context_;
    const GuestFrame& frame_;
    const uint32_t record_;
};

}  // namespace

// replay_build_plain_goal_record @0C0CE3A8: the original pushes r8..r13 and pr and reserves 776 bytes: a word at +0
// (the rotation's turn, later the player byte), a word at +4 and the 0x300-byte block buffer at +8. Returns 16 (the
// start it stores at +2).
int32_t replay_build_plain_goal_record(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 804;
    GuestFrame frame(kFrameBytes);
    return PlainGoalRecordBuilder(context.address, frame).build();
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0CE3A8, replay_build_plain_goal_record, game::match::replay_build_plain_goal_record)
