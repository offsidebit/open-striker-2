// Restarting the match's event ring - the record of the moving object (the ball): its sampled track, its
// orientation and its contact log - at a new point.
//
// Register protocol: the original builds the object's orientation in XMTRX (the back float bank) with pair moves
// and `ftrv`, then stores it through a bank swap (frchg; "fr0..fr15" there are XMTRX). Its callees read only their
// integer arguments (and the caller's r14, which this function leaves alone), so the front-bank float registers it
// leaves behind are not handed to anyone; XMTRX itself is global state and is reproduced exactly.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kResetEvents = 0x0C073494;     // match_ring_reset_events(ring)
constexpr uint32_t kStepObject = 0x0C072D70;      // match_step_moving_object(ring)
constexpr uint32_t kRecordSample = 0x0C07280C;    // match_ring_record_sample(ring)
constexpr uint32_t kHandleEvents = 0x0C072FAE;    // match_ring_handle_events(ring)
constexpr uint32_t kBeginAtPoint = 0x0C070C16;    // match_ring_begin_at_point(ring, x, y, z)
constexpr uint32_t kCopyWords = 0x0C10CDD0;       // mem_copy_words_then_low_bytes(destination, source, bytes)

// The ring record.
constexpr uint32_t kState = 0x00;                 // u8: 2 = no event handling after the restart
constexpr uint32_t kStartIndex = 0x04, kEndIndex = 0x08;    // words: the sampled span of the ring
constexpr uint32_t kWordC = 0x0C, kWordD = 0x10;  // words cleared by a full restart (meaning not established)
constexpr uint32_t kPreviousPosition = 0x20;      // x, y, z
constexpr uint32_t kPosition = 0x2C;              // x, y, z
constexpr uint32_t kOrientation = 0x58;           // 16 floats, column-major
constexpr uint32_t kSlots = 0x98;                 // the ring's 28-byte samples
constexpr uint32_t kSampleSize = 28;
constexpr uint32_t kCurrentSample = 14488, kPreviousSample = 14492;    // pointers into the slots
constexpr uint32_t kRestartCount = 14496;         // word
constexpr uint32_t kMark = 14700, kMarkCopy = 14708;
constexpr uint32_t kContactLog = 14772;           // 20-byte entries
constexpr uint32_t kKeptLogEntry = 15092;         // copy of the first log entry
constexpr uint32_t kLogCount = 15112;             // byte
constexpr uint32_t kKindWord = 15136, kKindWordSource = 15138;    // halfwords
constexpr uint32_t kWordE = 15492;                // word cleared by a full restart (meaning not established)
constexpr uint32_t kLogEntrySize = 20;

// A sample: three angle halfwords, then x, y, z.
constexpr uint32_t kSampleAngleX = 0, kSampleAngleY = 2, kSampleAngleZ = 4, kSamplePosition = 8;
constexpr uint8_t kStateNoEvents = 2;

constexpr uint32_t kSavedBytes = 12, kLocalBytes = 12;    // r12, r13, pr; then y, z, x

// The previous sample's position becomes the object's previous position (the pointer re-read for every axis).
void take_previous_position(uint32_t ring) {
    for (uint32_t axis = 0; axis < 3; ++axis) {
        const uint32_t sample = load<uint32_t>(ring + kPreviousSample);
        store<float>(ring + kPreviousPosition + 4 * axis, load<float>(sample + kSamplePosition + 4 * axis));
    }
}

// One of the current sample's angle halfwords, sign-extended as the original loads it.
uint32_t current_sample_angle(uint32_t ring, uint32_t offset) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(load<uint32_t>(ring + kCurrentSample) + offset)));
}

// Everything up to the event handling; false when the state byte says to skip it.
bool restart(uint32_t ring, float x, float y, float z) {
    GuestFrame frame(kSavedBytes + kLocalBytes);
    store<float>(frame[8], x);
    store<float>(frame[0], y);
    store<float>(frame[4], z);

    store<uint32_t>(ring + kMarkCopy, load<uint32_t>(ring + kMark));
    store<uint32_t>(ring + kRestartCount, load<uint32_t>(ring + kRestartCount) + 1);

    if (load<int32_t>(ring + kEndIndex) == 1) {
        take_previous_position(ring);
        store<uint8_t>(ring + kLogCount, 1);
        copy_struct_words(ring + kKeptLogEntry, ring + kContactLog, kLogEntrySize);
        store<int16_t>(ring + kKindWord, load<int16_t>(ring + kKindWordSource));
    } else {
        gfx::vector_unit::load_identity();
        math::rotate_current_y(current_sample_angle(ring, kSampleAngleY));
        math::rotate_current_z(current_sample_angle(ring, kSampleAngleZ));
        math::rotate_current_x(current_sample_angle(ring, kSampleAngleX));
        gfx::vector_unit::store_matrix(ring + kOrientation);

        call_game(kCopyWords, ring + kSlots, load<uint32_t>(ring + kPreviousSample), kSampleSize);
        store<uint32_t>(ring + kPreviousSample, ring + kSlots);
        store<uint32_t>(ring + kCurrentSample, ring + kSlots + kSampleSize);
        store<int32_t>(ring + kStartIndex, 1);
        store<int32_t>(ring + kEndIndex, 1);
        store<int32_t>(ring + kWordC, 0);
        store<int32_t>(ring + kWordD, 0);
        store<int32_t>(ring + kWordE, 0);
        take_previous_position(ring);
    }

    call_game(kResetEvents, ring);
    store<float>(ring + kPosition, load<float>(frame[8]));
    store<float>(ring + kPosition + 4, load<float>(frame[0]));
    store<float>(ring + kPosition + 8, load<float>(frame[4]));
    call_game(kStepObject, ring);
    call_game(kRecordSample, ring);
    return load<uint8_t>(ring + kState) != kStateNoEvents;
}

}  // namespace

// match_ring_begin_at_point(ring, x, y, z): keeps the mark (+14700 into +14708) and counts the restart. When the
// ring spans a single sample (end index 1) only the previous position is retaken, the contact log count becomes 1
// and its first entry is kept at +15092. Otherwise the ring is restarted from scratch: the orientation becomes the
// current sample's rotation (y, then z, then x angle), the previous sample moves to the first slot, the previous
// and current pointers become the first two slots and the indexes restart at 1. Then the events are reset, the
// object moves to (x, y, z) for one step, a sample is recorded and - unless the state byte says otherwise - the
// events are handled.
void begin_at_point(uint32_t ring, float x, float y, float z) {
    math::require_single_moves("match_ring_begin_at_point entered with FPSCR.SZ=1");
    // The callees use the caller's r14 (match_step_moving_object reads the context through it), untouched here.
    if (restart(ring, x, y, z)) tail_call_game(kHandleEvents, ring);   // jumped to after the frame is popped
}

// Restarts the event ring (the context's +4) at the midpoint of the translations (+48 of the 64-byte matrices)
// of the source player's bone matrices 18 and 19 at +1920, then clears the ring's events for that player
// (match_event_clear(ring, the source's slot byte +12)) and sets byte +45 of `player`. Each point is copied into
// the frame first (vec_copy_xyz_0x30), as the original does.
void match_restart_ring_at_midpoint(uint32_t player, uint32_t source, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;   // r13, pr, the two points and the saved player
    constexpr uint32_t kBoneMatrices = 1920, kBoneMatrixBytes = 64, kFirstBone = 18, kSecondBone = 19;
    constexpr uint32_t kCopyPoint = 0x0C109950;   // vec_copy_xyz_0x30(matrix, &x, &y, &z): the matrix's +48 point
    constexpr uint32_t kEventClear = 0x0C0711A0;  // match_event_clear(ring, slot)
    constexpr uint32_t kContextRing = 4, kSourceSlot = 12, kPlayerRestarted = 45;
    constexpr float kHalf = 0.5f;
    GuestFrame frame(kFrameBytes);
    const uint32_t first = frame[0], second = frame[12];   // x, y, z each
    call_game(kCopyPoint, source + kBoneMatrices + kSecondBone * kBoneMatrixBytes, first, first + 4, first + 8);
    call_game(kCopyPoint, source + kBoneMatrices + kFirstBone * kBoneMatrixBytes, second, second + 4, second + 8);
    for (uint32_t axis = 0; axis < 3; ++axis) {
        const uint32_t middle = first + 4 * axis;
        store<float>(middle, (load<float>(middle) + load<float>(second + 4 * axis)) * kHalf);
    }
    call_game(kBeginAtPoint, load<uint32_t>(context.address + kContextRing), load<float>(first), load<float>(first + 4),
              load<float>(first + 8));
    call_game(kEventClear, load<uint32_t>(context.address + kContextRing), load<int8_t>(source + kSourceSlot));
    store<uint8_t>(player + kPlayerRestarted, 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C070C16, match_ring_begin_at_point, game::match::begin_at_point)
VS2_GAME_FUNCTION(0x0C067570, match_restart_ring_at_midpoint, game::match::match_restart_ring_at_midpoint)
