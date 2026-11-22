// Replay capture: reset of the capture state and the address of a recorded
// frame's data.
//
// The capture buffer is organised in blocks of 16 frames (0x300 bytes). Each
// block holds four kinds of records sampled at different rates:
//
//     kind 1:  8 records of 12 bytes at +0      (every 2nd frame)
//     kind 2:  4 records of 116 bytes at +96    (every 4th frame)
//     kind 3:  2 records of 92 bytes at +560    (every 8th frame)
//     kind 4:  1 record of 24 bytes at +744     (once per block)
//
// Frames 0..9999 live in a fixed buffer; later frames in a second buffer
// whose address is kept in a global. The record contents are written by the
// replay_record_frame helpers (0C0D07FC..0C0D18EC).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCaptureMode = 0x0C29E168;    // u8: 0 idle, 1 started, 2 recording

}  // namespace

// replay_reset: back to capture mode 0 with the default fields.
void replay_reset() {
    constexpr uint32_t kField159 = 0x0C29E159;    // u8, default 7
    constexpr uint32_t kField15D = 0x0C29E15D;    // two u8, default 0
    constexpr uint32_t kField160 = 0x0C29E160;    // u8, default 99
    constexpr uint32_t kField164 = 0x0C29E164;    // u32, default 0
    store<uint8_t>(kCaptureMode, 0);
    store<uint8_t>(kField159, 7);
    store<uint8_t>(kField15D + 1, 0);
    store<uint8_t>(kField15D, 0);
    store<uint8_t>(kField160, 99);
    store<uint32_t>(kField164, 0);
}

// replay_record_address: address of the record of `kind` (0 = the block itself, 1..4
// as above; other kinds give the block) for capture frame `frame`.
uint32_t replay_record_address(uint32_t kind, int32_t frame) {
    constexpr int32_t kFirstBufferFrames = 10000;
    constexpr uint32_t kFirstBuffer = 0x0C25B790;
    constexpr uint32_t kSecondBufferPointer = 0x0C2B956C;
    constexpr uint32_t kBlockSize = 0x300;
    constexpr int32_t kFramesPerBlockShift = 4;    // 16 frames per block

    uint32_t block;
    if (frame < kFirstBufferFrames) {
        block = kFirstBuffer + static_cast<uint32_t>(frame >> kFramesPerBlockShift) * kBlockSize;
    } else {
        const int32_t blockIndex =
            static_cast<int32_t>(static_cast<uint32_t>(frame) - kFirstBufferFrames) >> kFramesPerBlockShift;
        block = load<uint32_t>(kSecondBufferPointer) + static_cast<uint32_t>(blockIndex) * kBlockSize;
    }

    // Per kind: which frame-number bits select the record, how far they are
    // shifted, the record size and the offset of the kind's area in the block.
    struct KindLayout {
        uint32_t frameBits, shift, recordSize, offset;
    };
    static constexpr KindLayout kLayouts[] = {
        {0xE, 1, 12, 0},     // kind 1
        {0xC, 2, 116, 96},   // kind 2
        {0x8, 3, 92, 560},   // kind 3
        {0x0, 0, 0, 744},    // kind 4
    };
    if (kind < 1 || kind > 4) return block;
    const KindLayout& layout = kLayouts[kind - 1];
    const uint32_t record = (static_cast<uint32_t>(frame) & layout.frameBits) >> layout.shift;
    return block + record * layout.recordSize + layout.offset;
}

// replay_begin: starts capturing (mode 1) with the capture buffer pointers
// reset: the start word is taken from the 16-bit value at 0C29E170, the end
// is 400 words later, and the write and read positions begin at the start.
// The match state's mode (s16 at +0x10 of the record behind the controller's
// +0x34) is remembered in a byte.
void replay_begin(ContextPointer context) {
    constexpr uint32_t kCaptureStartSource = 0x0C29E170;
    constexpr uint32_t kStart = 0x0C29E138, kEnd = 0x0C29E13C;
    constexpr uint32_t kWritePosition = 0x0C29E130, kReadPosition = 0x0C29E124;
    constexpr uint32_t kCleared[] = {0x0C29E128, 0x0C29E154};
    constexpr uint32_t kClearedByte = 0x0C29E158;
    constexpr uint32_t kInitialWords[] = {0x0C29E120, 0x0C29E11C};
    constexpr uint32_t kModeByte = 0x0C29E15F;
    constexpr uint32_t kCaptureLength = 400, kInitialValue = 256;
    constexpr uint32_t kModeOffset = 0x10;

    store<uint8_t>(kCaptureMode, 1);
    store<uint32_t>(kStart, load<uint16_t>(kCaptureStartSource));
    store<uint32_t>(kEnd, load<uint32_t>(kStart) + kCaptureLength);
    store<uint32_t>(kWritePosition, load<uint32_t>(kStart));
    store<uint32_t>(kReadPosition, load<uint32_t>(kStart));
    store<uint32_t>(kCleared[0], 0);
    store<uint32_t>(kCleared[1], 0);
    store<uint8_t>(kClearedByte, 0);
    store<uint32_t>(kInitialWords[0], kInitialValue);
    store<uint32_t>(kInitialWords[1], kInitialValue);
    store<uint8_t>(kModeByte, static_cast<uint8_t>(load<int16_t>(MatchContext(context).match_state() + kModeOffset)));
}

// replay_note_touch: remembers a touch while the replay note is idle (word at
// 0C2E48A0 zero): the index passed in, and the
// word at +14504 of the world object behind the controller's +4.
void replay_note_touch(ContextPointer context, uint32_t touch) {
    constexpr uint32_t kNoteState = 0x0C2E48A0, kTouch = 0x0C2E48A4, kTime = 0x0C2E48A8;
    constexpr uint32_t kTimeOffset = 14504;
    if (load<uint32_t>(kNoteState) != 0) return;
    store<uint32_t>(kTouch, touch);
    store<uint32_t>(kTime, load<uint32_t>(load<uint32_t>(context.address + 4) + kTimeOffset));
}

// replay_commit_note: while the replay note is idle, copies the remembered touch
// and time into the committed pair (0C2E48AC/B0) and two floats of the ball
// object (+12 and +16 of the object behind +14488 of the world) to
// 0C2E48B4/B8; then, in every case, marks the note taken (1) and the time
// as unset (-2).
void replay_commit_note(ContextPointer context) {
    constexpr uint32_t kNoteState = 0x0C2E48A0, kTouch = 0x0C2E48A4, kTime = 0x0C2E48A8;
    constexpr uint32_t kCommittedTouch = 0x0C2E48AC, kCommittedTime = 0x0C2E48B0;
    constexpr uint32_t kBallX = 0x0C2E48B4, kBallZ = 0x0C2E48B8;
    constexpr uint32_t kBallPointer = 14488, kBallXOffset = 12, kBallZOffset = 16;
    if (load<uint32_t>(kNoteState) == 0) {
        store<uint32_t>(kCommittedTouch, load<uint32_t>(kTouch));
        store<uint32_t>(kCommittedTime, load<uint32_t>(kTime));
        const uint32_t world = load<uint32_t>(context.address + 4);
        store<uint32_t>(kBallX, load<uint32_t>(load<uint32_t>(world + kBallPointer) + kBallXOffset));
        store<uint32_t>(kBallZ, load<uint32_t>(load<uint32_t>(world + kBallPointer) + kBallZOffset));
    }
    store<uint32_t>(kTouch, 1);
    store<int32_t>(kTime, -2);
}

// replay_record_frame: records one frame while the match is in sub-state
// 1..10: capture mode 2, the current block's first frame (and, once the
// buffer has wrapped, the next block's first frame, both kept inside the
// buffer's start..end range), the four kinds of records for the frame
// (0C0D07FC..0C0D18EC), then the next frame, wrapping to the start - and
// marking the wrap - at the end.
void replay_record_frame(ContextPointer context) {
    constexpr uint32_t kFrame = 0x0C29E124;         // frame being recorded (replay_begin: read position)
    constexpr uint32_t kBlockStart = 0x0C29E134;    // its block's first frame
    constexpr uint32_t kNextBlock = 0x0C29E130;     // the next block's first frame (replay_begin: write position)
    constexpr uint32_t kStart = 0x0C29E138, kEnd = 0x0C29E13C;
    constexpr uint32_t kWrapped = 0x0C29E158;       // s8: set once the frame has wrapped to the start
    constexpr uint32_t kBlockMask = ~15u;           // 16 frames per block
    constexpr uint32_t kFramesPerBlock = 16;
    constexpr uint32_t kStateSubstate = 0x10;
    static constexpr uint32_t kWriters[] = {0x0C0D07FC, 0x0C0D0C4C, 0x0C0D13A0, 0x0C0D18EC};

    store<uint8_t>(kCaptureMode, 2);
    const int16_t substate = load<int16_t>(MatchContext(context).match_state() + kStateSubstate);
    if (substate < 1 || substate > 10) return;

    GuestFrame frame(16);   // three saved registers and pr
    store<uint32_t>(kBlockStart, load<uint32_t>(kFrame) & kBlockMask);
    if (load<int8_t>(kWrapped) != 0) {
        if (!(load<int32_t>(kBlockStart) > load<int32_t>(kStart))) store<uint32_t>(kBlockStart, load<uint32_t>(kEnd));
        const uint32_t next = (load<uint32_t>(kFrame) + kFramesPerBlock) & kBlockMask;
        store<uint32_t>(kNextBlock, next);
        if (static_cast<int32_t>(next) >= load<int32_t>(kEnd)) store<uint32_t>(kNextBlock, load<uint32_t>(kStart));
    }
    for (const uint32_t writer : kWriters) call_game(writer, context, load<uint32_t>(kFrame));

    const uint32_t following = load<uint32_t>(kFrame) + 1;
    store<uint32_t>(kFrame, following);
    if (static_cast<int32_t>(following) >= load<int32_t>(kEnd)) {
        store<uint32_t>(kFrame, load<uint32_t>(kStart));
        store<uint8_t>(kWrapped, 1);
    }
}

// replay_copy_goal_record: copies goal record `from` (120 bytes at 0C29E1A0) onto record `to` and the capture frames
// behind it. The capture data starts at the record's first capture frame (u16 per record at 0C29E170). Records 7..10
// keep a shorter capture: when one of them is the target and its first event frame (+0) is beyond 176, the copy starts
// (start - 192) frames later, the record's event frames are moved back by as much, its +0/+6/+8 halfwords become
// 176, 16 and 146, and leading events before frame 16 are dropped (the rest moved down, the 5-bit event count at
// +10 decremented). Then 2304 words of capture data are copied when either record is one of 7..10, otherwise
// 4800. MACL is saved and restored around the products, as the original does.
void replay_copy_goal_record(int32_t to, int32_t from) {
    constexpr uint32_t kRecordAddress = 0x0C0D1B8C;     // replay_record_address(kind, frame)
    constexpr uint32_t kGoalRecords = 0x0C29E1A0, kGoalRecordSize = 120;
    constexpr uint32_t kCaptureStarts = 0x0C29E170;     // u16 per goal record
    constexpr uint32_t kBallKind = 0;
    constexpr int32_t kFirstShortRecord = 7, kShortRecordsEnd = 11;
    constexpr uint32_t kFirstFrame = 0, kHalf6 = 6, kHalf8 = 8, kEventCountByte = 10, kEvents = 24, kEventSize = 12;
    constexpr uint32_t kEventCountField = 2821;          // bitfield of the halfword at +10: offset 11, width 5
    constexpr int32_t kShortStart = 176, kShortShift = 192;
    constexpr int16_t kShortHalf6 = 16;
    constexpr uint32_t kHalf8Offset = 65506;             // +8 = +0 - 30
    constexpr int16_t kFirstKeptFrame = 16;
    constexpr uint32_t kShortWords = 2304, kLongWords = 4800;
    const auto is_short = [](int32_t record) { return record >= kFirstShortRecord && record < kShortRecordsEnd; };
    const auto capture_start = [](int32_t record) {
        return static_cast<uint32_t>(load<uint16_t>(kCaptureStarts + 2 * static_cast<uint32_t>(record)));
    };
    const auto event_count = [](uint32_t record) { return load<int8_t>(record + kEventCountByte) & 0x1F; };
    const SavedMacl savedMacl;
    // Saved r8..r13, pr, MACL and 12 bytes of locals.
    GuestFrame frame(44);
    const uint32_t target = kGoalRecords + multiply_32(kGoalRecordSize, static_cast<uint32_t>(to));
    const uint32_t source = kGoalRecords + multiply_32(kGoalRecordSize, static_cast<uint32_t>(from));
    copy_words_unrolled(target, source, kGoalRecordSize);
    uint32_t captureSource = call_game<uint32_t>(kRecordAddress, kBallKind, capture_start(from));
    bool shortCopy = false;
    if (is_short(to)) {
        shortCopy = true;
        const int32_t start = load<uint16_t>(target + kFirstFrame);
        const uint32_t shift = static_cast<uint32_t>(start - kShortShift);
        if (start > kShortStart) {
            captureSource = call_game<uint32_t>(kRecordAddress, kBallKind, capture_start(from) + shift);
            store<int16_t>(target + kHalf6, kShortHalf6);
            store<int16_t>(target + kFirstFrame, static_cast<int16_t>(kShortStart));
            store<int16_t>(
                target + kHalf8,
                static_cast<int16_t>(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(target + kFirstFrame))) +
                                     kHalf8Offset));
            for (int32_t event = 0; event < event_count(target); ++event) {
                const uint32_t entry = target + kEvents + kEventSize * static_cast<uint32_t>(event);
                store<int16_t>(entry, static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(entry)) - shift));
            }
            while (load<int16_t>(target + kEvents) < kFirstKeptFrame) {
                for (int32_t event = 0; event < event_count(target) - 1; ++event) {
                    const uint32_t entry = target + kEvents + kEventSize * static_cast<uint32_t>(event);
                    copy_struct_words(entry, entry + kEventSize, kEventSize);
                }
                bitfield_store_u16(target + kEventCountByte, kEventCountField,
                                   static_cast<uint32_t>(event_count(target) - 1));
            }
        }
    }
    const uint32_t captureTarget = call_game<uint32_t>(kRecordAddress, kBallKind, capture_start(to));
    if (is_short(from)) shortCopy = true;
    const uint32_t words = shortCopy ? kShortWords : kLongWords;
    for (uint32_t word = 0; word < words; ++word) {
        store<uint32_t>(captureTarget + 4 * word, load<uint32_t>(captureSource + 4 * word));
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0CDAF6, replay_reset, game::match::replay_reset)
VS2_GAME_FUNCTION(0x0C0D1B8C, replay_record_address, game::match::replay_record_address)
VS2_GAME_FUNCTION(0x0C0CDB64, replay_begin, game::match::replay_begin)
VS2_GAME_FUNCTION(0x0C0D77C4, replay_note_touch, game::match::replay_note_touch)
VS2_GAME_FUNCTION(0x0C0D77DE, replay_commit_note, game::match::replay_commit_note)
VS2_GAME_FUNCTION(0x0C0CDBAC, replay_record_frame, game::match::replay_record_frame)
VS2_GAME_FUNCTION(0x0C0D1C1A, replay_copy_goal_record, game::match::replay_copy_goal_record)
