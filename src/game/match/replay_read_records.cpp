// The goal record built straight from the capture, for a goal whose play pair's +112 is 3 (phase_handlers.cpp,
// 0C0CDC92): a shorter sibling of replay_build_goal_record (replay_goal_record.cpp). It
//   1. rotates the capture ring when the capture has wrapped (the oldest block back to the ring's start);
//   2. writes the record's header: length, the play slot, the per-side settings word, the venue and the HUD word;
//   3. reads every captured frame back (ball, players, kind-3 and kind-4 records) until the ball is in a goal, and
//      turns each kind-3 contact into an event (merging one that repeats the event before it, keeping six);
//   4. appends the goal event and sets the camera's first shot (53) and the replay's two start frames.
// Goal record 0 is at 0C29E1A0: +0 the window's length, +2 and +6 two start frames, +10 a halfword of bitfields
// (event count in the low five bits), +16 the settings word, +20 the HUD word, +24 up to six 12-byte events.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

// Game functions called.
constexpr uint32_t kRecordAddress = 0x0C0D1B8C;       // replay_record_address(kind, frame)
constexpr uint32_t kCopyBytes = 0x0C10CDD0;           // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kStartGoalPlayback = 0x0C0D0038;   // replay_start_goal_playback(restore, index, window)
constexpr uint32_t kReadBallFrame = 0x0C0D09F8;       // replay_read_kind1_record(frame, fraction): ball -> 0C29DD28
constexpr uint32_t kReadPlayerFrame = 0x0C0D0EF6;     // replay_read_player_frame(frame, fraction)
constexpr uint32_t kReadPlayersFrame = 0x0C0D1696;    // replay_read_kind3_record(frame, fraction)
constexpr uint32_t kReadKind4Frame = 0x0C0D19EC;      // replay_read_kind4_record(frame)
// Loop heads, where the original's back-edges keep their safe points.
constexpr uint32_t kTurnLoop = 0x0C0CDCC8;            // capture ring: one turn
constexpr uint32_t kBlockLoop = 0x0C0CDD1C;           // capture ring: one block moved down
constexpr uint32_t kTouchLoop = 0x0C0CDF80;           // one captured frame

// The capture ring (frame numbers, s32).
constexpr uint32_t kWritePosition = 0x0C29E130;
constexpr uint32_t kFrameLimit = 0x0C29E134;
constexpr uint32_t kRingStart = 0x0C29E138, kRingEnd = 0x0C29E13C;
constexpr uint32_t kWrapped = 0x0C29E158;             // s8: the capture has wrapped to the ring's start
constexpr uint32_t kCaptureMode = 0x0C29E168;         // u8
constexpr uint8_t kBuildingRecord = 3;
constexpr int32_t kFramesPerBlock = 16;
constexpr uint32_t kBlockKind = 0;                    // replay_record_address kind 0: the block itself
constexpr uint32_t kBlockWords = 192;                 // 0x300 bytes

// The frame read back by the replay readers.
constexpr uint32_t kFrameBallX = 0x0C29DD28;          // float
constexpr uint32_t kFrameOwner = 0x0C29DD38;          // s32: the ball's owner, 0..21 (its low byte is read)
constexpr uint32_t kActionIndex = 0x0C29DDA4;         // u32 per player slot: the player's action
constexpr uint32_t kContactKind = 0x0C29E050;         // s8: kind-3 contact kind, 0 for none
constexpr uint32_t kContactSlot = 0x0C29E051;         // s8: the contact's player, -2 for the ball's owner
constexpr uint32_t kContactOther = 0x0C29E052;        // s8: the contact's other player
constexpr uint32_t kLastEventFrame = 0x0C29E16C;      // u16: the frame of the event before the newest

// Other globals.
constexpr uint32_t kSideWords = 0x0C2C023C;           // u32 per side
constexpr uint32_t kSpecialTeamMode = 0x0C2C0244;     // u32: 1 gives team 37's side word 2
constexpr uint32_t kGoalFlags = 0x0C2E4734;           // u8
constexpr uint32_t kGoalPoints = 0x0C2E4878;          // s32

// Match context.
constexpr uint32_t kPlayBlock = 8, kPlayTeamIndex = 28, kPlayWord120 = 120;
constexpr uint32_t kMatchRecord = 12;
constexpr uint32_t kCamera = 28, kShotCode = 206, kPreviousShotCode = 207;
constexpr uint32_t kVenue = 32;                       // pointer to a byte
constexpr uint32_t kHud = 36, kHudWord = 168;
constexpr uint32_t kTeams = 76;                       // team record pointers
constexpr uint32_t kTeamPlaySlot = 824;               // s16 of the team record
constexpr int8_t kSpecialTeam = 37;
constexpr uint8_t kFirstShot = 53;

// Goal record layout.
constexpr uint32_t kGoalRecord = 0x0C29E1A0;
constexpr uint32_t kStart = 2, kLateStart = 6;        // u16 frames
constexpr uint32_t kCodes = 10, kSideByte = 11, kSettings = 16, kHudCopy = 20;
constexpr uint32_t kEvents = 24, kEventSize = 12;
constexpr uint32_t kEventListBytes = 72;              // six events
constexpr uint32_t kFullEventCount = 7;

// Bitfields (offset of the field from the top in bits 8..15, width in bits 0..7).
constexpr uint32_t kEventCountField = 0x0B05;         // halfword +10, bits 0..4
constexpr uint32_t kScoringSideField = 0x0402;        // halfword +10, bits 10..11
constexpr uint32_t kPlaySlotField = 0x0605;           // halfword +10, bits 5..9
constexpr uint32_t kVenueField = 0x0004;              // halfword +10, bits 12..15
constexpr uint32_t kTouchTypeField = 0x0002;          // event word +8, bits 30..31
constexpr uint32_t kContactKindField = 0x0205;        // event word +8, bits 25..29
constexpr uint32_t kContactOtherField = 0x0706;       // event word +8, bits 19..24 (signed)

constexpr float kGoalLineX = 0x1.a4e9a2p+5f;          // 52.614079 (0x425274D1): the ball is in a goal
constexpr int32_t kStartLead = 60;
constexpr int16_t kEarliestStart = 16;

// Read-modify-write of one byte, halfword or word, as the original's `and`/`or` sequences do.
void mask_byte(uint32_t address, uint8_t keep, uint8_t set = 0) {
    store<uint8_t>(address, static_cast<uint8_t>((load<int8_t>(address) & keep) | set));
}
void mask_halfword(uint32_t address, uint16_t keep) {
    store<uint16_t>(address, static_cast<uint16_t>(load<int16_t>(address) & keep));
}
void mask_word(uint32_t address, uint32_t keep) { store<uint32_t>(address, load<uint32_t>(address) & keep); }

uint32_t sign_extend(int32_t value) { return static_cast<uint32_t>(value); }

// `a - b` of two frame words, wrapping like the original's sub.
int32_t frame_difference(uint32_t a, uint32_t b) {
    return static_cast<int32_t>(load<uint32_t>(a) - load<uint32_t>(b));
}

// 192 words copied a word at a time, first to last (the original's inline loops).
void copy_block(uint32_t destination, uint32_t source) {
    for (uint32_t i = 0; i < kBlockWords; ++i) store<uint32_t>(destination + 4 * i, load<uint32_t>(source + 4 * i));
}

uint32_t block_frame(int32_t block) {
    return static_cast<uint32_t>(kFramesPerBlock) * static_cast<uint32_t>(block) + load<uint32_t>(kRingStart);
}

// The record's event count: the low five bits of byte +10 (re-read at every use, as the original does).
int32_t event_count() { return load<int8_t>(kGoalRecord + kCodes) & 0x1F; }
// Event `index`; a negative index addresses the bytes before the list, as the original's arithmetic does.
uint32_t event_address(int32_t index) {
    return kGoalRecord + kEvents + kEventSize * static_cast<uint32_t>(index);
}
// Stores the five-bit count and returns it as stored (what bfswu leaves in r0).
uint32_t set_event_count(uint32_t count) {
    bitfield_store_u16(kGoalRecord + kCodes, kEventCountField, count);
    return count & 0x1F;
}

// Two six-bit fields of the event word +8 (bits 7..12 and 13..18), cleared.
void clear_spare_fields(uint32_t event) {
    mask_halfword(event + 8, 0xE07F);
    mask_word(event + 8, 0xFFF81FFF);
}

// The start frame `lead` frames before the event's frame, at least 16.
uint16_t start_before(int16_t eventFrame) {
    const uint32_t start = sign_extend(eventFrame) - kStartLead;
    return static_cast<int16_t>(start) >= kEarliestStart ? static_cast<uint16_t>(start)
                                                        : static_cast<uint16_t>(kEarliestStart);
}

// ---- 1. capture ring: each turn keeps the first block in the local buffer, moves every other block down one place
// and puts the kept block last, once per whole block before the write position; then the frame limit is rebased and
// writing starts at 0.
void rotate_capture_ring(uint32_t buffer) {
    for (int32_t turn = 0; turn < game_div(frame_difference(kWritePosition, kRingStart), kFramesPerBlock); ++turn) {
        if (turn > 0) loop_back_edge(kTurnLoop);
        copy_block(buffer, call_game<uint32_t>(kRecordAddress, kBlockKind, load<uint32_t>(kRingStart)));
        for (int32_t block = 1; block < game_div(frame_difference(kRingEnd, kRingStart), kFramesPerBlock); ++block) {
            if (block > 1) loop_back_edge(kBlockLoop);
            const uint32_t from = call_game<uint32_t>(kRecordAddress, kBlockKind, block_frame(block));
            const uint32_t to = call_game<uint32_t>(kRecordAddress, kBlockKind, block_frame(block - 1));
            copy_block(to, from);
        }
        copy_block(call_game<uint32_t>(kRecordAddress, kBlockKind, load<uint32_t>(kRingEnd) - kFramesPerBlock),
                   buffer);
    }
    const uint32_t written = load<uint32_t>(kWritePosition);
    if (static_cast<int32_t>(load<uint32_t>(kFrameLimit) - written) < load<int32_t>(kRingStart)) {
        store<uint32_t>(kFrameLimit, load<uint32_t>(kFrameLimit) - written + load<uint32_t>(kRingEnd));
    } else {
        store<uint32_t>(kFrameLimit, load<uint32_t>(kFrameLimit) - written);
    }
    store<uint32_t>(kWritePosition, 0);
}

// ---- 2. header
void write_header(uint32_t context) {
    const uint32_t r = kGoalRecord;
    store<uint16_t>(r, static_cast<uint16_t>(load<int16_t>(kFrameLimit) - load<uint32_t>(kRingStart)));
    const uint32_t teamIndex = load<uint32_t>(load<uint32_t>(context + kPlayBlock) + kPlayTeamIndex);
    const uint32_t team = load<uint32_t>(context + kTeams + (teamIndex << 2));
    bitfield_store_u16(r + kCodes, kPlaySlotField, sign_extend(load<int16_t>(team + kTeamPlaySlot)));

    // The settings word +16, side 0 in the high half and side 1 (fields 36 bytes on in the match record) below it.
    const uint32_t settings = r + kSettings;
    const auto side_field = [context](uint32_t offset) { return load<uint32_t>(context + kMatchRecord) + offset; };
    bitfield_store_u32(settings, 0x0005, load<uint8_t>(side_field(50)));
    bitfield_store_u32(settings, 0x0506, sign_extend(load<int8_t>(side_field(44))));
    bitfield_store_u32(settings, 0x0D01, sign_extend(load<int8_t>(side_field(43))));
    bitfield_store_u32(settings, 0x0B02, load<uint32_t>(kSideWords));
    bitfield_store_u32(settings, 0x0E01, load<uint32_t>(side_field(68)));
    bitfield_store_u32(settings, 0x0F01, sign_extend(load<int8_t>(side_field(48))));
    bitfield_store_u32(settings, 0x1005, load<uint8_t>(side_field(86)));
    bitfield_store_u32(settings, 0x1506, sign_extend(load<int8_t>(side_field(80))));
    bitfield_store_u32(settings, 0x1D01, sign_extend(load<int8_t>(side_field(79))));
    bitfield_store_u32(settings, 0x1B02, load<uint32_t>(kSideWords + 4));
    bitfield_store_u32(settings, 0x1E01, load<uint32_t>(side_field(104)));
    bitfield_store_u32(settings, 0x1F01, sign_extend(load<int8_t>(side_field(84))));

    // In the special team mode a side playing team 37 gets side word 2 (bits 3..4 of byte +18 for side 0, of byte
    // +16 for side 1).
    if (load<uint32_t>(kSpecialTeamMode) == 1) {
        if (load<int8_t>(side_field(44)) == kSpecialTeam) mask_byte(r + 18, 0xE7, 0x10);
        if (load<int8_t>(side_field(80)) == kSpecialTeam) mask_byte(r + 16, 0xE7, 0x10);
    }
    bitfield_store_u16(r + kCodes, kVenueField, load<uint8_t>(load<uint32_t>(context + kVenue)));
    store<uint32_t>(r + kHudCopy, load<uint32_t>(load<uint32_t>(context + kHud) + kHudWord));
    mask_byte(r + kCodes, 0xE0);   // no events yet
}

// ---- 3. a kind-3 contact becomes the next event. Returns whether its team equals the play block's word +120
// (the event then may repeat the one before it).
bool add_contact_event(uint32_t context, uint32_t frame) {
    const uint32_t event = event_address(event_count());
    store<uint16_t>(event, static_cast<uint16_t>(frame));
    const int8_t contact = load<int8_t>(kContactSlot);
    store<int8_t>(event + 2, contact == -2 ? load<int8_t>(kFrameOwner) : contact);
    store<uint8_t>(event + 3, load<int8_t>(event + 2) >= 11 ? 1 : 0);
    store<uint16_t>(event + 4,
                    static_cast<uint16_t>(load<uint32_t>(kActionIndex + 4 * signed_index(load<int8_t>(event + 2)))));
    mask_byte(event + 11, 0x3F);   // touch type 0: a contact
    bitfield_store_u32(event + 8, kContactKindField, sign_extend(load<int8_t>(kContactKind)));
    bitfield_store_s32(event + 8, kContactOtherField, sign_extend(load<int8_t>(kContactOther)));
    mask_byte(event + 8, 0xBF);
    clear_spare_fields(event);
    const uint32_t word120 = load<uint32_t>(load<uint32_t>(context + kPlayBlock) + kPlayWord120);
    return word120 == sign_extend(load<int8_t>(event + 3));
}

// The new event (at the count) against the one before it: when they are a frame apart at most, with the same
// player and action, the newer one replaces the older (copied over it when the older was an on-ball touch and the
// newer a contact) and the count steps back. Then a contact before it whose other player is the newest event's
// player gets flag 6. `lastEvent` follows the original's r11: the event before the newest, each time it is taken.
void merge_repeated_event(uint32_t& lastEvent) {
    if (event_count() <= 0) return;
    const uint32_t newer = event_address(event_count());
    lastEvent = event_address(event_count() - 1);
    const int32_t gap = static_cast<int32_t>(sign_extend(load<int16_t>(newer)) - sign_extend(load<int16_t>(lastEvent)));
    if (gap <= 1 && load<int8_t>(newer + 2) == load<int8_t>(lastEvent + 2) &&
        load<int16_t>(newer + 4) == load<int16_t>(lastEvent + 4)) {
        const uint32_t newerType = bitfield_extract_u32(newer + 8, kTouchTypeField);
        const uint32_t olderType = bitfield_extract_u32(lastEvent + 8, kTouchTypeField);
        if (newerType == 0 && olderType == 1) {
            const uint32_t to = event_address(event_count() - 1);
            const uint32_t from = event_address(event_count());
            call_game(kCopyBytes, to, from, kEventSize);
        }
        bitfield_store_u16(kGoalRecord + kCodes, kEventCountField, sign_extend(event_count() - 1));
    }
    if (event_count() <= 0) return;
    lastEvent = event_address(event_count() - 1);
    if (bitfield_extract_u32(lastEvent + 8, kTouchTypeField) != 0) return;
    const int32_t player = load<int8_t>(event_address(event_count()) + 2);
    if (bitfield_extract_s32(lastEvent + 8, kContactOtherField) == player) mask_byte(lastEvent + 8, 0xFF, 0x40);
}

}  // namespace

// replay_read_records_step @0C0CDC92: the original pushes r8..r13, fr15 and pr and reserves 776 bytes: a counter at
// +0, a spare word at +4 and the 0x300-byte block buffer at +8 (the capture ring rotation's spare block).
void replay_read_records_step(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 808, kBlockBuffer = 8;
    GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    store<uint8_t>(kCaptureMode, kBuildingRecord);
    if (load<int8_t>(kWrapped) != 0) rotate_capture_ring(frame[kBlockBuffer]);
    write_header(ctx);
    store<uint16_t>(kLastEventFrame, 0);
    call_game(kStartGoalPlayback, 0u, 0u, 0u);

    // ---- 3. the captured frames, from the second block on, until the ball is in a goal or the window ends.
    uint32_t lastEvent = kGoalRecord + kEvents;          // r11
    uint32_t cursor = load<uint32_t>(kRingStart) + kFramesPerBlock;
    uint32_t frameNumber = kFramesPerBlock;              // the cursor, counted from the window's start
    for (bool first = true;; first = false) {
        const uint32_t windowEnd = load<uint16_t>(kGoalRecord) + load<uint32_t>(kRingStart);
        if (static_cast<int32_t>(cursor) >= static_cast<int32_t>(windowEnd)) break;
        if (!first) loop_back_edge(kTouchLoop);
        call_game(kReadBallFrame, cursor, 0u);
        call_game(kReadPlayerFrame, cursor, 0u);
        call_game(kReadPlayersFrame, cursor, 0u);
        call_game(kReadKind4Frame, cursor, 0u);
        if (std::fabs(load<float>(kFrameBallX)) > kGoalLineX) {   // the ball is in a goal: the window ends
            mask_byte(kGoalRecord + kSideByte, 0xF3, load<float>(kFrameBallX) > 0.0f ? 0x00 : 0x04);
            break;
        }
        if (load<int8_t>(kContactKind) != 0 && add_contact_event(ctx, frameNumber)) {
            if (event_count() > 0) merge_repeated_event(lastEvent);
            if (set_event_count(sign_extend(event_count() + 1)) == kFullEventCount) {
                call_game(kCopyBytes, kGoalRecord + kEvents, kGoalRecord + kEvents + kEventSize, kEventListBytes);
                bitfield_store_u16(kGoalRecord + kCodes, kEventCountField, sign_extend(event_count() - 1));
            }
            store<uint16_t>(kLastEventFrame, static_cast<uint16_t>(load<int16_t>(event_address(event_count() - 1))));
        }
        ++cursor;
        ++frameNumber;
    }

    // ---- 4. the goal event: the owner, the scoring side's team, no action.
    const uint32_t goal = event_address(event_count());
    store<uint16_t>(goal, static_cast<uint16_t>(frameNumber));
    store<int8_t>(goal + 2, load<int8_t>(kFrameOwner));
    store<uint8_t>(goal + 3, static_cast<uint8_t>(bitfield_extract_s16(kGoalRecord + kCodes, kScoringSideField)));
    mask_byte(goal + 8, 0xFF, 0x40);
    mask_byte(goal + 11, 0x3F);
    clear_spare_fields(goal);
    mask_halfword(goal + 10, 0xFE07);
    mask_byte(goal + 11, 0xC1);
    store<uint16_t>(goal + 4, 0);
    bitfield_store_u16(kGoalRecord + kCodes, kEventCountField, sign_extend(event_count() + 1));
    store<uint8_t>(kGoalFlags, 0);
    store<uint32_t>(kGoalPoints, 0);

    // The first shot, and the two start frames: 60 frames before the event two before the end (at least 16); the
    // first store of +2, from the last event looked at, is overwritten at once.
    const int32_t count = event_count();
    store<uint8_t>(load<uint32_t>(ctx + kCamera) + kShotCode, kFirstShot);
    const int16_t lateFrame = load<int16_t>(event_address(count - 2));
    store<uint16_t>(kGoalRecord + kStart, static_cast<uint16_t>(sign_extend(load<int16_t>(lastEvent)) + 65476u));
    store<uint16_t>(kGoalRecord + kStart, start_before(lateFrame));
    const int32_t early = event_count() - 2 >= 0 ? event_count() - 2 : 0;
    store<uint16_t>(kGoalRecord + kLateStart, start_before(load<int16_t>(event_address(early))));
    const uint32_t camera = load<uint32_t>(ctx + kCamera);
    store<int8_t>(camera + kPreviousShotCode, load<int8_t>(camera + kShotCode));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0CDC92, replay_read_records_step, game::match::replay_read_records_step)
