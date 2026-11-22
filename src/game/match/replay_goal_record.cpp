// Building the goal record: right after a goal, the replay code turns the frames captured since the last restart into
// the record the goal replay plays (goal record 0 at 0C29E1A0, 120 bytes), and picks the replay's first camera shot.
//
// The record holds the replayed window (+0 its length in frames, +2 and +6 two start frames, +4 the end, +8 the
// capture's frame limit), the match settings it was played with (+10..+20) and from +24 up to six 12-byte events,
// the ball touches of the build-up; the last event is the goal itself. replay_build_goal_record runs in phases:
//   1. capture ring: when the capture has wrapped round its ring, the 16-frame blocks are rotated until the oldest
//      frame is at the ring's start again;
//   2. header: length, codes, the per-side settings word;
//   3. touches: every captured frame is read back (ball, players, kind-3 and kind-4 records) and each change of the
//      ball's owner, of the player on the ball, and each contact the kind-3 record reports becomes an event; an
//      event that repeats the one before it is merged into it, and the list keeps the last six;
//   4. the goal event and the end of the window, then goal_evaluate_score classifies the goal (type at 0C2E4874);
//   5. the first camera shot (camera record +206, numbered as in camera/replay_director.cpp) by goal type and a roll
//      of 0..99, then refined by the build-up (passes of the scoring team, the ball's height, a through ball, two
//      kind-2 contacts, no net hit, some random variety), and the replay's two start frames;
//   6. storing: the record is copied to its goal slot (7..10) and, when it is at least as good as the match's
//      best, to the highlight slot.
#include <cmath>
#include <cstdint>
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

// Game functions called.
constexpr uint32_t kRandomUnit = 0x0C10AA1C;          // rand_float_abs() -> [0, 1]
constexpr uint32_t kRecordAddress = 0x0C0D1B8C;       // replay_record_address(kind, frame)
constexpr uint32_t kCopyWords = 0x0C0CDA18;           // mem_copy_words(destination, source, words)
constexpr uint32_t kCopyBytes = 0x0C10CDD0;           // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kStartGoalPlayback = 0x0C0D0038;   // replay_start_goal_playback(restore, index, window)
constexpr uint32_t kReadBallFrame = 0x0C0D09F8;       // replay_read_kind1_record(frame, fraction): ball -> 0C29DD28
constexpr uint32_t kReadPlayerFrame = 0x0C0D0EF6;     // replay_read_player_frame(frame, fraction)
constexpr uint32_t kReadPlayersFrame = 0x0C0D1696;    // replay_read_kind3_record(frame, fraction): -> 0C29DF48..
constexpr uint32_t kReadKind4Frame = 0x0C0D19EC;      // replay_read_kind4_record(frame)
constexpr uint32_t kEvaluateScore = 0x0C0D7848;       // goal_evaluate_score()
constexpr uint32_t kProbeCell = 0x0C100360;           // player_probe_cell(team, slot, x, z) -> 4 on a hit
constexpr uint32_t kShotDistance = 0x0C0D8BB0;        // goal_shot_distance(record, index) -> float
constexpr uint32_t kClearToScore = 0x0C0ACD7C;        // goal_is_clear_to_score() -> 0 / 1
constexpr uint32_t kCopyGoalRecord = 0x0C0D1C1A;      // replay_copy_goal_record(to, from)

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

// The frame read back by the replay readers.
constexpr uint32_t kFrameBallX = 0x0C29DD28, kFrameBallY = 0x0C29DD2C;   // floats
constexpr uint32_t kFrameBallSlot = 0x0C29DD34;      // s32: the player on the ball, 0..21
constexpr uint32_t kFrameOwner = 0x0C29DD38;         // s32: the ball's owner, 0..21
constexpr uint32_t kActionIndex = 0x0C29DDA4;        // u32 per player slot: the player's action
constexpr uint32_t kFramePlayerX = 0x0C29DF48;       // float per player slot
constexpr uint32_t kContactKind = 0x0C29E050;        // s8: kind-3 contact kind, 0 for none
constexpr uint32_t kContactSlot = 0x0C29E051;        // s8: the contact's player, -2 for the ball's owner
constexpr uint32_t kContactOther = 0x0C29E052;       // s8: the contact's other player

// Goal slots and the match's best goal.
constexpr uint32_t kNextGoalSlot = 0x0C29E159;       // u8: next goal record slot (7..11)
constexpr uint32_t kSideGoalSlots = 0x0C29E15D;      // u8 per side: the side's goal slot in match state 9
constexpr uint32_t kReplayKind = 0x0C29E15F;         // s8: 8 and 9 rank the goal lower
constexpr uint32_t kBestRank = 0x0C29E160;           // u8: rank of the highlight (lower is better, 99 at reset)
constexpr uint32_t kBestPoints = 0x0C29E164;         // s32: points of the highlight
constexpr uint32_t kSlotModeFlags = 0x0C285490;      // u32 per goal slot 7..10: 1 when stored in state mode 1
constexpr int8_t kFirstGoalSlot = 7, kGoalSlotLimit = 11;
constexpr uint8_t kLastNextGoalSlot = 11;

// Goal evaluation (goal_evaluate.cpp).
constexpr uint32_t kGoalType = 0x0C2E4874;           // u32 goal type shown, 1..14
constexpr uint32_t kGoalPoints = 0x0C2E4878;         // s32
constexpr uint32_t kGoalFlags = 0x0C2E4734;          // u8
constexpr uint32_t kShotBall = 0x0C2E487C;           // three floats: the ball at the shot
constexpr uint32_t kScorerEvent = 0x0C2E489C;        // s32 event index of the scorer's touch
constexpr int32_t kNoScorer = -2;

// Other globals.
constexpr uint32_t kAlternateWord = 0x0C2855CC;      // u32: picks code 3 rather than 1 at record +13
constexpr uint32_t kSideWords = 0x0C2C023C;          // u32 per side
constexpr uint32_t kSpecialTeamMode = 0x0C2C0244;    // u32: 1 gives team 37's side word 2
constexpr uint32_t kRestartFlag = 0x0C29E16E;        // s8
constexpr uint32_t kNetHitMask = 0x0C2DDFE0;         // u8: kind bits of the nets hit in a goal
constexpr uint32_t kHalfword6530 = 0x0C2E6530;       // u16, set to 1 for goal type 2
constexpr uint32_t kZeroPair = 0x0C140E84;           // two floats (0, 0): where the defender search starts

// Match context and its records.
constexpr uint32_t kWorld = 4, kWorldBall = 14488, kBallZ = 16;   // the ball object and its z
constexpr uint32_t kPlayBlock = 8, kPlayMode = 112, kPlaySlot = 176;
constexpr uint32_t kMatchRecord = 12, kHighlightSlot = 11;
constexpr uint32_t kCamera = 28, kShotCode = 206, kPreviousShotCode = 207;
constexpr uint32_t kVenue = 32;                      // pointer to a byte
constexpr uint32_t kHud = 36, kHudWord = 168;
constexpr uint32_t kMatchState = 52, kStateCode = 16, kStateCode2 = 18, kStateMode = 84;
constexpr uint32_t kTeams = 76;                      // two team record pointers
constexpr uint32_t kTeamScale = 72;                  // float
constexpr uint32_t kTeamCodeBeyond = 60, kTeamCodeWithin = 61, kTeamByte957 = 957;   // s8

constexpr int16_t kStateRestart = 9, kStateGoal = 10;
constexpr uint32_t kPlayModeNoEvaluate = 3;
constexpr int8_t kSpecialTeam = 37;
constexpr int32_t kPlayersPerTeam = 11, kPlayers = 22;
constexpr int32_t kNoPlayer = 22;                    // "nobody" before the first frame
constexpr int32_t kNoSlot = -2;

// Goal record layout.
constexpr uint32_t kGoalRecord = 0x0C29E1A0;          // record 0: the last goal
constexpr uint32_t kStart = 2, kEnd = 4, kLateStart = 6, kLimit = 8;   // u16 frames
constexpr uint32_t kCodes = 10;                       // halfword of bitfields (see the field constants)
constexpr uint32_t kSideByte = 11, kFlags13 = 13, kSettings = 16, kHudCopy = 20;
constexpr uint32_t kEvents = 24, kEventSize = 12;
constexpr uint32_t kMaxEvents = 6;

// Bitfields (offset of the field from the top in bits 8..15, width in bits 0..7).
constexpr uint32_t kEventCountField = 0x0B05;         // halfword +10, bits 0..4
constexpr uint32_t kScoringSideField = 0x0402;        // halfword +10, bits 10..11
constexpr uint32_t kPlaySlotField = 0x0605;           // halfword +10, bits 5..9
constexpr uint32_t kVenueField = 0x0004;              // halfword +10, bits 12..15
constexpr uint32_t kTouchTypeField = 0x0002;          // event word +8, bits 30..31
constexpr uint32_t kContactKindField = 0x0205;        // event word +8, bits 25..29
constexpr uint32_t kContactOtherField = 0x0706;       // event word +8, bits 19..24 (signed)
constexpr uint32_t kFlag6Field = 0x1901;              // event word +8, bit 6

// Touch types (event word +8, top two bits).
constexpr uint32_t kTouchContact = 0, kTouchOnBall = 1, kTouchOwner = 2;
constexpr uint32_t kContactKind2 = 2;

constexpr float kPercent = 100.0f;
constexpr float kGoalLineX = 0x1.a4e9a2p+5f;          // 52.614079 (0x425274D1): the ball is in a goal
constexpr float kCellSplit = 0x1.787aep+5f;           // 47.06 (0x423C3D70)
constexpr float kLowBall = 1.5f;
constexpr float kLongShot = 30.0f;
constexpr float kNearestStart = 100.0f;
constexpr float kScorerAhead = 7.5f;
constexpr float kVarietyChance = 0x1.333332p-2f;      // 0.3 (0x3E999999)
constexpr float kVarietyShots = 8.0f;

constexpr int32_t kWindowAfterGoal = 30;
constexpr int32_t kLeadShort = 30, kLeadLong = 60, kLeadPass = 120, kLeadFromEnd = 240;
constexpr int16_t kEarliestStart = 16;
constexpr int16_t kActionLimit = 928;
constexpr int32_t kOwnerEventSpacing = 5;

// Read-modify-write of one byte, halfword or word, as the original's `and`/`or` sequences do.
void mask_byte(uint32_t address, uint8_t keep, uint8_t set = 0) {
    store<uint8_t>(address, static_cast<uint8_t>((load<int8_t>(address) & keep) | set));
}
void mask_halfword(uint32_t address, uint16_t keep) {
    store<uint16_t>(address, static_cast<uint16_t>(load<int16_t>(address) & keep));
}
void mask_word(uint32_t address, uint32_t keep) { store<uint32_t>(address, load<uint32_t>(address) & keep); }

uint32_t sign_extend(int32_t value) { return static_cast<uint32_t>(value); }
int32_t word(uint32_t address) { return load<int32_t>(address); }

// `a - b` of two frame words, wrapping like the original's sub.
int32_t frame_difference(uint32_t a, uint32_t b) { return static_cast<int32_t>(load<uint32_t>(a) - load<uint32_t>(b)); }

// The camera shot for a roll: the first band the roll is below, otherwise `otherwise`.
struct RollBand {
    int32_t below;
    uint8_t shot;
};
uint8_t shot_for_roll(int32_t roll, std::initializer_list<RollBand> bands, uint8_t otherwise) {
    for (const RollBand& band : bands) {
        if (roll < band.below) return band.shot;
    }
    return otherwise;
}

// One event of a goal record: a touch of the ball.
class GoalEvent : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int16_t frame() const { return load<int16_t>(at(0)); }       // frames since the window's start
    void set_frame(int32_t frame) const { store<uint16_t>(at(0), static_cast<uint16_t>(frame)); }
    int8_t player() const { return load<int8_t>(at(2)); }        // slot 0..21 (team = slot / 11)
    void set_player(int8_t slot) const { store<int8_t>(at(2), slot); }
    void set_team(uint32_t team) const { store<uint8_t>(at(3), static_cast<uint8_t>(team)); }
    int16_t action() const { return load<int16_t>(at(4)); }
    void set_action(uint32_t action) const { store<uint16_t>(at(4), static_cast<uint16_t>(action)); }
    // The action of player `slot` from the per-slot table (0C29DDA4).
    void set_action_of(uint32_t slot) const { set_action(load<uint32_t>(kActionIndex + 4 * slot)); }

    uint32_t touch_type() const { return bitfield_extract_u32(at(8), kTouchTypeField); }
    void set_touch_type(uint32_t type) const { mask_byte(at(11), 0x3F, static_cast<uint8_t>(type << 6)); }
    uint32_t contact_kind() const { return bitfield_extract_u32(at(8), kContactKindField); }
    void set_contact_kind(int8_t kind) const { bitfield_store_u32(at(8), kContactKindField, sign_extend(kind)); }
    int32_t contact_other() const { return bitfield_extract_s32(at(8), kContactOtherField); }
    void set_contact_other(int8_t slot) const { bitfield_store_s32(at(8), kContactOtherField, sign_extend(slot)); }
    // Bit 6 of byte +8 (the replay director's flag 6): on the goal event, the last owner plays for the scoring
    // side; on a contact, the next touch is by the contact's other player.
    bool flag_6() const { return (load<int8_t>(at(8)) & 0x40) != 0; }
    void set_flag_6() const { mask_byte(at(8), 0xFF, 0x40); }
    void clear_flag_6() const { mask_byte(at(8), 0xBF); }
    void store_flag_6(uint32_t value) const { bitfield_store_u32(at(8), kFlag6Field, value); }
    // Two six-bit fields of the word at +8 (bits 7..12 and 13..18) that this builder only ever clears.
    void clear_spare_fields() const {
        mask_halfword(at(8), 0xE07F);
        mask_word(at(8), 0xFFF81FFF);
    }
    // The contact's other player and kind, cleared for touches that are not contacts.
    void clear_contact() const {
        mask_halfword(at(10), 0xFE07);
        mask_byte(at(11), 0xC1);
    }
};

// The goal record being built.
class GoalRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t length() const { return load<uint16_t>(at(0)); }
    int16_t signed_length() const { return load<int16_t>(at(0)); }
    void set_length(int32_t frames) const { store<uint16_t>(at(0), static_cast<uint16_t>(frames)); }
    void set_frame_field(uint32_t offset, int32_t frame) const {
        store<uint16_t>(at(offset), static_cast<uint16_t>(frame));
    }

    // The event count: the low five bits of byte +10, or the same bits through the halfword's bitfield.
    int32_t event_count() const { return load<int8_t>(at(kCodes)) & 0x1F; }
    uint32_t stored_event_count() const { return bitfield_extract_s16(at(kCodes), kEventCountField); }
    // Stores the five-bit count and returns it as stored (what bfswu leaves in r0).
    uint32_t set_event_count(uint32_t count) const {
        bitfield_store_u16(at(kCodes), kEventCountField, count);
        return count & 0x1F;
    }
    void clear_event_count() const { mask_byte(at(kCodes), 0xE0); }

    uint32_t scoring_side() const { return bitfield_extract_s16(at(kCodes), kScoringSideField); }
    bool scoring_side_zero() const { return static_cast<uint16_t>(scoring_side()) == 0; }
    // Bits 2..3 of byte +11 are the scoring side's bits of the halfword.
    void set_scoring_side(bool sideOne) const { mask_byte(at(kSideByte), 0xF3, sideOne ? 0x04 : 0x00); }
    void set_play_slot(uint32_t slot) const { bitfield_store_u16(at(kCodes), kPlaySlotField, slot); }

    // Event `index` (negative indices address the bytes before the list, as the original's arithmetic does).
    uint32_t event_address(int32_t index) const { return at(kEvents) + kEventSize * static_cast<uint32_t>(index); }
    GoalEvent event(int32_t index) const { return GoalEvent(event_address(index)); }
};

class GoalRecordBuilder {
public:
    GoalRecordBuilder(uint32_t context, uint32_t blockBuffer)
        : context_(context), buffer_(blockBuffer), record_(kGoalRecord), previous_(kGoalRecord + kEvents) {}

    void build() {
        roll_ = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomUnit) * kPercent));
        store<int8_t>(kCaptureMode, kBuildingRecord);
        if (load<int8_t>(kWrapped) != 0) rotate_capture_ring();
        write_header();
        call_game(kStartGoalPlayback, 0u, 0u, 0u);
        collect_touches();
        append_goal_event();
        if (should_evaluate()) call_game(kEvaluateScore);
        choose_first_shot();
        count_build_up_passes();
        refine_shot_2();
        adjust_start_for_type_14();
        check_through_ball();
        refine_shot_variety();
        set_replay_starts();
        store_record();
    }

private:
    // ---- 1. capture ring
    // Each turn keeps the first block aside, moves every other block down one place and puts the kept block last,
    // once per whole block before the write position; then the frame limit is rebased and writing starts at 0.
    void rotate_capture_ring() const {
        for (int32_t turn = 0; turn < frame_difference(kWritePosition, kRingStart) / kFramesPerBlock; ++turn) {
            call_game(kCopyWords, buffer_, call_game<uint32_t>(kRecordAddress, kBlockKind, word(kRingStart)),
                      kBlockWords);
            for (int32_t block = 1; block < frame_difference(kRingEnd, kRingStart) / kFramesPerBlock; ++block) {
                const uint32_t from = call_game<uint32_t>(kRecordAddress, kBlockKind, block_frame(block));
                const uint32_t to = call_game<uint32_t>(kRecordAddress, kBlockKind, block_frame(block - 1));
                call_game(kCopyWords, to, from, kBlockWords);
            }
            const uint32_t last = call_game<uint32_t>(kRecordAddress, kBlockKind, load<uint32_t>(kRingEnd) - 16);
            call_game(kCopyWords, last, buffer_, kBlockWords);
        }
        if (frame_difference(kFrameLimit, kWritePosition) < word(kRingStart)) {
            store<uint32_t>(kFrameLimit,
                            load<uint32_t>(kFrameLimit) - load<uint32_t>(kWritePosition) + load<uint32_t>(kRingEnd));
        } else {
            store<uint32_t>(kFrameLimit, load<uint32_t>(kFrameLimit) - load<uint32_t>(kWritePosition));
        }
        store<uint32_t>(kWritePosition, 0);
    }

    static uint32_t block_frame(int32_t block) {
        return static_cast<uint32_t>(kFramesPerBlock) * static_cast<uint32_t>(block) + load<uint32_t>(kRingStart);
    }

    // ---- 2. header
    void write_header() const {
        const uint32_t r = record_.address();
        record_.set_length(load<int16_t>(kFrameLimit) - load<int16_t>(kRingStart));
        record_.set_play_slot(sign_extend(load<int16_t>(play_block() + kPlaySlot)));
        // +13: two two-bit codes, the high pair when the match record's byte +35 is 0, the next pair when it is 1
        // (3 with the alternate word set, else 1).
        mask_byte(r + kFlags13, 0x3F);
        mask_byte(r + kFlags13, 0xCF);
        if (load<int8_t>(match_record() + 35) == 0) {
            mask_byte(r + kFlags13, 0x3F, load<uint32_t>(kAlternateWord) != 0 ? 0xC0 : 0x40);
        }
        if (load<uint8_t>(match_record() + 35) == 1) {
            mask_byte(r + kFlags13, 0xCF, load<uint32_t>(kAlternateWord) != 0 ? 0x30 : 0x10);
        }
        write_side_settings();
        mark_special_team_sides();
        bitfield_store_u16(r + kCodes, kVenueField, load<uint8_t>(load<uint32_t>(context_ + kVenue)));
        store<uint32_t>(r + kHudCopy, load<uint32_t>(load<uint32_t>(context_ + kHud) + kHudWord));
        record_.clear_event_count();
    }

    // The settings word +16, per side (side 0 in the high half) from the side's block of the match record (blocks
    // 36 bytes apart): a five-bit code (+7), the team (+1, six bits), a flag (+0), the side word (two bits), a flag
    // word (+25) and a flag (+5).
    void write_side_settings() const {
        const uint32_t settings = record_.address() + kSettings;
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
                mask_byte(record_.address() + 18 - 2 * side, 0xE7, 0x10);
            }
        }
    }

    // ---- 3. touches
    void collect_touches() {
        int32_t lastOwnerFrame = 0;          // frame of the last owner event
        int32_t lastOnBall = kNoPlayer;      // the player of the last on-ball event
        int32_t previousOwner = kNoPlayer;   // the owner in the frame before
        int32_t cursor = word(kRingStart) + kFramesPerBlock;
        frame_ = kFramesPerBlock;            // the cursor, counted from the window's start
        while (cursor < static_cast<int32_t>(record_.length() + load<uint32_t>(kRingStart))) {
            call_game(kReadBallFrame, cursor, 0u);
            call_game(kReadPlayerFrame, cursor, 0u);
            call_game(kReadPlayersFrame, cursor, 0u);
            call_game(kReadKind4Frame, cursor);
            if (std::fabs(load<float>(kFrameBallX)) > kGoalLineX) {   // the ball is in a goal: the window ends
                record_.set_scoring_side(!(load<float>(kFrameBallX) > 0.0f));
                return;
            }
            bool added = false;
            const int32_t owner = word(kFrameOwner);
            if (word(kFrameBallSlot) != owner && owner != previousOwner &&
                frame_ - lastOwnerFrame > kOwnerEventSpacing) {
                const GoalEvent event = next_event();
                event.set_frame(frame_);
                lastOwnerFrame = static_cast<int16_t>(frame_);
                event.set_player(load<int8_t>(kFrameOwner));
                event.set_team(word(kFrameOwner) >= kPlayersPerTeam);
                event.set_action_of(load<uint32_t>(kFrameOwner));
                event.set_touch_type(kTouchOwner);
                clear_non_contact_fields(event);
                added = true;
            }
            const int32_t onBall = word(kFrameBallSlot);
            if (onBall == word(kFrameOwner) && onBall != lastOnBall && onBall != kNoSlot) {
                const GoalEvent event = next_event();
                event.set_frame(frame_);
                lastOnBall = word(kFrameBallSlot);
                event.set_player(static_cast<int8_t>(lastOnBall));
                event.set_team(lastOnBall >= kPlayersPerTeam);
                event.set_action_of(static_cast<uint32_t>(lastOnBall));
                event.set_touch_type(kTouchOnBall);
                clear_non_contact_fields(event);
                added = true;
            }
            if (load<int8_t>(kContactKind) != 0) {
                const GoalEvent event = next_event();
                event.set_frame(frame_);
                event.set_player(load<int8_t>(kContactSlot) != kNoSlot ? load<int8_t>(kContactSlot)
                                                                       : load<int8_t>(kFrameOwner));
                event.set_team(lastOnBall >= kPlayersPerTeam);   // the last on-ball player's team, as the original
                event.set_action_of(sign_extend(event.player()));
                event.set_touch_type(kTouchContact);
                event.set_contact_kind(load<int8_t>(kContactKind));
                event.set_contact_other(load<int8_t>(kContactOther));
                event.clear_flag_6();
                event.clear_spare_fields();
                added = true;
            }
            if (added) merge_and_count();
            previousOwner = word(kFrameOwner);
            ++cursor;
            ++frame_;
        }
    }

    static void clear_non_contact_fields(const GoalEvent& event) {
        event.clear_flag_6();
        event.clear_spare_fields();
        event.clear_contact();
    }

    GoalEvent next_event() const { return record_.event(record_.event_count()); }

    // The event just written (one past the list) joins it. One that repeats the previous touch (at most a frame
    // later, same player and action) is dropped - replacing the previous one when it is a contact after an on-ball
    // touch. A contact whose other player makes the next touch is marked (flag 6). The list keeps its last six.
    void merge_and_count() {
        if (record_.event_count() > 0) {
            const GoalEvent added = record_.event(record_.event_count());
            previous_ = record_.event_address(record_.event_count() - 1);
            const GoalEvent previous(previous_);
            if (added.frame() - previous.frame() <= 1 && added.player() == previous.player() &&
                added.action() == previous.action()) {
                const uint32_t addedType = added.touch_type();
                const uint32_t previousType = previous.touch_type();
                if (addedType == kTouchContact && previousType == kTouchOnBall) {
                    call_game(kCopyBytes, record_.event_address(record_.event_count() - 1),
                              record_.event_address(record_.event_count()), kEventSize);
                }
                record_.set_event_count(record_.stored_event_count() - 1);
            }
            if (record_.event_count() > 0) {
                previous_ = record_.event_address(record_.event_count() - 1);
                const GoalEvent contact(previous_);
                if (contact.touch_type() == kTouchContact) {
                    const int8_t next = record_.event(record_.event_count()).player();
                    if (next == contact.contact_other()) contact.set_flag_6();
                }
            }
        }
        if (record_.set_event_count(record_.stored_event_count() + 1) == kMaxEvents + 1) {
            const uint32_t events = record_.address() + kEvents;
            call_game(kCopyBytes, events, events + kEventSize, kMaxEvents * kEventSize);
            record_.set_event_count(record_.stored_event_count() - 1);
        }
    }

    // ---- 4. the goal event and the window's end (30 frames after the goal's frame, at most the length)
    void append_goal_event() {
        const GoalEvent goal = next_event();
        goal.set_frame(frame_);
        goal.set_player(load<int8_t>(kFrameOwner));
        goal.set_team(record_.scoring_side());
        const uint32_t ownerTeam = word(kFrameOwner) >= kPlayersPerTeam;
        ownerOnScoringSide_ = ownerTeam == record_.scoring_side();
        goal.store_flag_6(ownerOnScoringSide_);
        goal.set_touch_type(kTouchContact);
        goal.clear_spare_fields();
        goal.clear_contact();
        goal.set_action(0);
        record_.set_event_count(record_.stored_event_count() + 1);

        const GoalEvent last = record_.event(record_.event_count() - 1);
        if (static_cast<int32_t>(record_.length()) - last.frame() > kWindowAfterGoal) {
            record_.set_frame_field(kEnd, last.frame() + kWindowAfterGoal);
        } else {
            record_.set_frame_field(kEnd, record_.signed_length());
        }
        record_.set_frame_field(kLimit, load<int16_t>(kFrameLimit));
        store<uint8_t>(kGoalFlags, 0);
    }

    bool should_evaluate() const {
        return load<int16_t>(match_state() + kStateCode) != kStateRestart &&
               load<uint32_t>(play_block() + kPlayMode) != kPlayModeNoEvaluate && load<int8_t>(kRestartFlag) == 0 &&
               load<int16_t>(match_state() + kStateCode2) == kStateGoal;
    }

    // ---- 5. the first camera shot
    void choose_first_shot() {
        replayStart_ = kEarliestStart;
        passes_ = 0;
        event_ = record_.event_address(record_.event_count() - 2);   // the last touch before the goal
        switch (load<uint32_t>(kGoalType)) {
            case 1:
                set_shot(shot_for_roll(roll_, {{30, 31}, {60, 0}}, 6));
                start_before_event(kLeadLong);
                break;
            case 2: store<uint16_t>(kHalfword6530, 1); [[fallthrough]];
            case 5:
            case 6:
                set_shot(probed_cell_shot());
                start_before_event(kLeadShort);
                break;
            case 3:
                if (load<int32_t>(kScorerEvent) == kNoScorer) {
                    set_shot(shot_for_roll(roll_, {{60, 30}, {80, 29}}, 6));
                } else {
                    set_shot(shot_for_roll(roll_, {{60, 0}, {80, 29}}, 6));
                }
                start_before_event(kLeadLong);
                break;
            case 8: set_shot(shot_for_roll(roll_, {{50, 0}}, 11)); break;
            case 9:
                set_shot(shot_for_roll(roll_, {{30, 0}, {70, 15}}, 6));
                start_before_event(kLeadLong);
                break;
            case 14: set_shot(6); break;
            default:   // the other types, and any value outside 1..14
                set_shot(shot_for_roll(roll_, {{50, 0}}, 2));
                break;
        }
    }

    // The replay starts `lead` frames before the event looked at.
    void start_before_event(int32_t lead) { replayStart_ = static_cast<int16_t>(GoalEvent(event_).frame() - lead); }

    // Goal types 2, 5 and 6: a shot in the scoring team's probed cell (player_probe_cell 4) is split by 47.06 less
    // the shot's second coordinate, scaled by the team's float +72; the team's code byte for that half (+60 beyond,
    // +61 within) at 2 gives shot 32 instead of 0 for a low roll. The middle rolls pick 6, the upper 22 or 4 by the
    // sign of the ball's z.
    uint8_t probed_cell_shot() const {
        const uint32_t team = load<uint32_t>(context_ + kTeams + 4 * record_.scoring_side());
        const int32_t cell =
            call_game<int32_t>(kProbeCell, team, 2u, load<float>(kShotBall), load<float>(kShotBall + 8));
        bool codeTwo = false;
        if (cell == 4) {
            const float split = load<float>(team + kTeamScale) * (kCellSplit - load<float>(kShotBall + 4));
            const int8_t code = load<float>(kShotBall) > split ? load<int8_t>(team + kTeamCodeBeyond)
                                                               : load<int8_t>(team + kTeamCodeWithin);
            codeTwo = code == 2;
        }
        if (roll_ < 50) return codeTwo ? 32 : 0;
        if (roll_ < 70) return 6;
        if (roll_ < 85 && ball_z() > 0.0f) return 22;
        return 4;
    }

    // Passes inside the scoring team in the build-up: each moves the start to 120 frames before the passer's touch
    // (so does a touch with flag 6), and they are counted. A touch is looked at only when the entry before it (the
    // cursor's previous position) has an action in 0..928.
    void count_build_up_passes() {
        for (int32_t i = 0; i < record_.event_count() - 1; ++i) {
            const int16_t action = GoalEvent(event_).action();   // read before the cursor moves on
            event_ = record_.event_address(i);
            if (action < 0 || action > kActionLimit) continue;
            if (GoalEvent(event_).flag_6() && i != 0) start_before_previous();
            if (i == 0) continue;
            const int8_t player = GoalEvent(event_).player();
            previous_ = record_.event_address(i - 1);
            if (game_div(player, kPlayersPerTeam) != game_div(GoalEvent(previous_).player(), kPlayersPerTeam)) continue;
            if (player == GoalEvent(previous_).player()) continue;
            if (static_cast<int32_t>(record_.scoring_side()) != game_div(player, kPlayersPerTeam)) continue;
            start_before_previous();
            ++passes_;
        }
    }

    void start_before_previous() {
        if (replayStart_ > GoalEvent(previous_).frame() - kLeadPass) {
            replayStart_ = static_cast<int16_t>(GoalEvent(previous_).frame() - kLeadPass);
        }
    }

    // Shot 2 becomes 3 after two or more passes, 1 after one; without passes, 32 when the ball never rose above 1.5
    // (every second recorded frame) and the shot came from beyond 30.
    void refine_shot_2() const {
        if (shot() != 2) return;
        if (passes_ > 0) {
            set_shot(passes_ > 1 ? 3 : 1);
            return;
        }
        uint32_t rose = 0;
        for (int32_t frame = 0; frame < static_cast<int32_t>(record_.length()); frame += 2) {
            call_game(kReadBallFrame, frame, 0u);
            if (load<float>(kFrameBallY) > kLowBall) {
                rose = 1;
                break;
            }
        }
        if (rose == 0 && call_game<float>(kShotDistance, record_.address(), 0u) > kLongShot) set_shot(32);
    }

    // Goal type 14: with the conceding team's byte +957 at 2 or more the replay starts 30 frames before the last
    // touch.
    void adjust_start_for_type_14() {
        if (load<uint32_t>(kGoalType) != 14) return;
        const uint32_t conceding = load<uint32_t>(context_ + kTeams + 4 * (1 - record_.scoring_side()));
        if (load<int8_t>(conceding + kTeamByte957) >= 2) start_before_event(kLeadShort);
    }

    // A through ball (shot 24, the replay starting 60 frames before the pass): the scorer's last team mate on the
    // ball before him passed; at the touch after the pass at most one defender was beyond the scorer and the nearest
    // of them more than 1 away; at the pass at least two defenders were beyond the scorer, the passer was not beyond
    // the second-deepest defender and the scorer was more than 7.5 ahead of the passer. "Beyond" is toward the goal
    // the scoring side attacks: larger x for side 0, smaller for side 1.
    void check_through_ball() {
        event_ = record_.event_address(record_.event_count() - 1);   // the goal
        int32_t passer = -1;
        for (int32_t i = record_.event_count() - 2; i >= 0; --i) {
            previous_ = record_.event_address(i);
            if (GoalEvent(event_).player() != GoalEvent(previous_).player()) {
                passer = i;
                break;
            }
        }
        if (passer < 0) return;
        if (static_cast<uint32_t>(game_div(GoalEvent(event_).player(), kPlayersPerTeam)) != record_.scoring_side()) {
            return;
        }

        int32_t beyond = 0;
        float nearest = kNearestStart;
        previous_ = record_.event_address(passer) + kEventSize;   // the touch after the pass
        call_game(kReadPlayersFrame, static_cast<int32_t>(GoalEvent(previous_).frame()), 0u);
        for (int32_t i = 0; i < kPlayers; ++i) {
            if (!is_defender(i)) continue;
            if (record_.scoring_side_zero()) {
                if (player_x(i) > scorer_x()) {
                    ++beyond;
                    const float gap = player_x(i) - scorer_x();
                    if (nearest > gap) nearest = gap;
                }
            } else if (scorer_x() > player_x(i)) {
                ++beyond;
                const float gap = scorer_x() - player_x(i);
                if (nearest > gap) nearest = gap;
            }
        }
        previous_ = record_.event_address(passer);
        if (!(nearest > 1.0f)) return;
        if (beyond > 1) return;
        if (static_cast<uint32_t>(game_div(GoalEvent(previous_).player(), kPlayersPerTeam)) != record_.scoring_side()) {
            return;
        }

        float deepest = load<float>(kZeroPair), secondDeepest = load<float>(kZeroPair + 4);
        beyond = 0;
        call_game(kReadPlayersFrame, static_cast<int32_t>(GoalEvent(previous_).frame()), 0u);
        for (int32_t i = 0; i < kPlayers; ++i) {
            if (!is_defender(i)) continue;
            if (record_.scoring_side_zero()) {
                if (player_x(i) > scorer_x()) ++beyond;
            } else if (scorer_x() > player_x(i)) {
                ++beyond;
            }
        }
        for (int32_t i = 0; i < kPlayers; ++i) {
            if (!is_defender(i)) continue;
            if (record_.scoring_side_zero()) {
                if (player_x(i) > deepest) {
                    secondDeepest = deepest;
                    deepest = player_x(i);
                } else if (player_x(i) > secondDeepest) {
                    secondDeepest = player_x(i);
                }
            } else if (deepest > player_x(i)) {
                secondDeepest = deepest;
                deepest = player_x(i);
            } else if (secondDeepest > player_x(i)) {
                secondDeepest = player_x(i);
            }
        }
        float ahead;
        if (record_.scoring_side_zero()) {
            ahead = scorer_x() - passer_x();
            if (passer_x() > secondDeepest) beyond = 0;
        } else {
            ahead = passer_x() - scorer_x();
            if (secondDeepest > passer_x()) beyond = 0;
        }
        if (beyond >= 2 && ahead > kScorerAhead) {
            set_shot(24);
            record_.set_frame_field(kStart, GoalEvent(previous_).frame() - kLeadLong);
        }
    }

    bool is_defender(int32_t slot) const {
        return static_cast<uint32_t>(game_div(slot, kPlayersPerTeam)) != record_.scoring_side();
    }
    float scorer_x() const { return player_x(GoalEvent(event_).player()); }
    float passer_x() const { return player_x(GoalEvent(previous_).player()); }

    // No net hit: shot 16. The last two touches before the goal both kind-2 contacts: shot 27, the replay starting 60
    // frames before the first of them. Then shots 1..3 are replaced three times in ten by a random shot 0..7.
    void refine_shot_variety() {
        if (load<int8_t>(kNetHitMask) == 0) set_shot(16);
        const GoalEvent lastTouch(record_.event_address(record_.event_count() - 2));
        previous_ = record_.event_address(record_.event_count() - 3);
        if (lastTouch.contact_kind() == kContactKind2 && GoalEvent(previous_).contact_kind() == kContactKind2) {
            replayStart_ = static_cast<int16_t>(GoalEvent(previous_).frame() - kLeadLong);
            set_shot(27);
        }
        if (shot() > 8) return;
        if (!(kVarietyChance > call_game<float>(kRandomUnit))) return;
        const uint8_t current = shot();
        if (current == 1 || current == 2 || current == 3) {
            const uint32_t shotCode = load<uint32_t>(context_ + kCamera) + kShotCode;   // read before the call
            const float unit = call_game<float>(kRandomUnit);
            store<uint8_t>(shotCode, static_cast<uint8_t>(op_ftrc(unit * kVarietyShots)));
        }
    }

    // The two start frames, never before 16: +2 the chosen one (240 before the end for shot 2, 16 for shots 8 and
    // 12), +6 60 frames before the last touch. The camera keeps the first shot at +207; goal type 13 then shows 10.
    void set_replay_starts() {
        const uint8_t current = shot();
        if (current == 2) {
            replayStart_ = static_cast<int16_t>(record_.signed_length() - kLeadFromEnd);
        } else if (current == 8 || current == 12) {
            replayStart_ = kEarliestStart;
        }
        if (replayStart_ < kEarliestStart) replayStart_ = kEarliestStart;
        record_.set_frame_field(kStart, replayStart_);

        int32_t lastTouch = record_.event_count() - 2;
        if (lastTouch < 0) lastTouch = 0;
        replayStart_ = static_cast<int16_t>(record_.event(lastTouch).frame() - kLeadLong);
        if (replayStart_ < kEarliestStart) replayStart_ = kEarliestStart;
        record_.set_frame_field(kLateStart, replayStart_);

        const uint32_t camera = load<uint32_t>(context_ + kCamera);
        store<int8_t>(camera + kPreviousShotCode, load<int8_t>(camera + kShotCode));
        if (load<uint32_t>(kGoalType) == 13) set_shot(10);
    }

    // ---- 6. storing
    // A goal that counts (or one by a side whose match-record flag, +60 for side 0 and +96 for side 1, is set) is
    // copied to its goal slot: the next one, or in match state 9 the side's own. In state mode 1 the copy is made
    // with the other team's play slot and the side bit flipped, then both are put back. The highlight slot (match
    // record +11, plus one) then takes it when its rank (0; 1 for replay kinds 8 and 9; 2 when the last owner did not
    // play for the scoring side) is at most the best's and, at rank 0, its points reach the best's.
    void store_record() const {
        const uint32_t sideZeroFlag = load<int8_t>(match_record() + 60) != 0 && record_.scoring_side() == 0 ? 1 : 0;
        const uint32_t sideOneFlag = load<int8_t>(match_record() + 96) != 0 && record_.scoring_side() == 1 ? 1 : 0;
        if (call_game<int32_t>(kClearToScore) != 1 && sideZeroFlag == 0 && sideOneFlag == 0) return;

        int8_t slot;
        if (load<int16_t>(match_state() + kStateCode) == kStateRestart) {
            if (load<int8_t>(kSideGoalSlots + record_.scoring_side()) == 0) {
                store<int8_t>(kSideGoalSlots + record_.scoring_side(), load<int8_t>(kNextGoalSlot));
                store<int8_t>(kNextGoalSlot, static_cast<int8_t>(load<int8_t>(kNextGoalSlot) + 1));
            }
            slot = load<int8_t>(kSideGoalSlots + record_.scoring_side());
        } else {
            slot = load<int8_t>(kNextGoalSlot);
        }
        if (state_mode_one()) {
            const int32_t mirrored = static_cast<int32_t>(load<uint32_t>(play_block() + kPlaySlot) + kPlayersPerTeam);
            record_.set_play_slot(static_cast<uint32_t>(game_mod(mirrored, kPlayers)));
            record_.set_scoring_side(load<float>(kFrameBallX) > 0.0f);
        }
        if (slot < kGoalSlotLimit) call_game(kCopyGoalRecord, static_cast<int32_t>(slot), 0u);
        if (slot >= kFirstGoalSlot && slot < kGoalSlotLimit) {
            const uint32_t flag = kSlotModeFlags + 4 * static_cast<uint32_t>(slot - kFirstGoalSlot);
            store<uint32_t>(flag, state_mode_one() ? 1 : 0);
        }
        if (state_mode_one()) {
            record_.set_play_slot(sign_extend(load<int16_t>(play_block() + kPlaySlot)));
            record_.set_scoring_side(!(load<float>(kFrameBallX) > 0.0f));
        }
        if (load<int16_t>(match_state() + kStateCode) != kStateRestart) {
            store<int8_t>(kNextGoalSlot, static_cast<int8_t>(load<int8_t>(kNextGoalSlot) + 1));
        }
        if (load<uint8_t>(kNextGoalSlot) > kLastNextGoalSlot) store<uint8_t>(kNextGoalSlot, kLastNextGoalSlot);

        const bool counts = call_game<int32_t>(kClearToScore) == 1 ||
                            (load<int8_t>(match_record() + 96) == 0 && sideZeroFlag != 0) ||
                            (load<int8_t>(match_record() + 60) == 0 && sideOneFlag != 0);
        if (!counts) return;
        const uint8_t replayKind = static_cast<uint8_t>(load<int8_t>(kReplayKind));
        int32_t rank = 0;
        if (replayKind == 8 || replayKind == 9) rank = 1;
        if (ownerOnScoringSide_ == 0) rank = 2;
        if (rank > static_cast<int32_t>(load<uint8_t>(kBestRank))) return;
        if (rank == 0 && load<int32_t>(kBestPoints) > load<int32_t>(kGoalPoints)) return;
        if (rank == 0) store<uint32_t>(kBestPoints, load<uint32_t>(kGoalPoints));
        call_game(kCopyGoalRecord, load<uint8_t>(match_record() + kHighlightSlot) + 1u, 0u);
        store<uint8_t>(kBestRank, static_cast<uint8_t>(rank));
    }

    // ---- context access (re-read at every use, as the original does)
    uint32_t play_block() const { return load<uint32_t>(context_ + kPlayBlock); }
    uint32_t match_record() const { return load<uint32_t>(context_ + kMatchRecord); }
    uint32_t match_state() const { return load<uint32_t>(context_ + kMatchState); }
    bool state_mode_one() const { return load<uint32_t>(match_state() + kStateMode) == 1; }
    float ball_z() const {
        return load<float>(load<uint32_t>(load<uint32_t>(context_ + kWorld) + kWorldBall) + kBallZ);
    }
    uint8_t shot() const { return load<uint8_t>(load<uint32_t>(context_ + kCamera) + kShotCode); }
    void set_shot(uint8_t code) const { store<uint8_t>(load<uint32_t>(context_ + kCamera) + kShotCode, code); }
    static float player_x(int32_t slot) { return load<float>(kFramePlayerX + 4 * static_cast<uint32_t>(slot)); }

    const uint32_t context_, buffer_;
    const GoalRecord record_;
    int32_t roll_ = 0;                 // 0..99
    int32_t frame_ = 0;                // the frame scanned, from the window's start
    int32_t passes_ = 0;               // passes inside the scoring team in the build-up
    int16_t replayStart_ = kEarliestStart;
    uint32_t ownerOnScoringSide_ = 0;  // the goal's last owner plays for the scoring side
    uint32_t event_ = 0;               // the event looked at (the original's cursor, kept between phases)
    uint32_t previous_;                // the event before it, likewise kept between phases
};

}  // namespace

// replay_build_goal_record @0C0CE7A8: the original pushes r8..r11 and pr and reserves 900 bytes. Its locals are
// words of that frame; the only one whose address is taken is the 0x300-byte block buffer at +132, the capture ring
// rotation's spare block.
void replay_build_goal_record(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 920, kBlockBuffer = 132;
    GuestFrame frame(kFrameBytes);
    GoalRecordBuilder(context.address, frame[kBlockBuffer]).build();
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0CE7A8, replay_build_goal_record, game::match::replay_build_goal_record)
