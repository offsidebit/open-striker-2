// The match's event ring and its two small look-ahead queues.
//
// One record holds a ring of 512 timestamped positions (each entry: a 16-bit
// time and two more 16-bit values, then an x, y, z position; what the
// positions track - presumably the ball - is inferred, not verified) and,
// next to it, two queues of up to eight ring sequence numbers that other
// code peeks at relative to their heads. Sequence numbers count every entry
// ever written; the ring slot of sequence n is n & 0x1FF.
//
// The meaning of the queues is not established yet: their entries are
// sequence numbers at or ahead of the ring's counter, and callers in match_01
// peek a few places past the head. Names are neutral.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

// 32-bit wrapping arithmetic, as the SH-4 add/sub.
int32_t wrap_add(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
}
int32_t wrap_sub(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
}

// A ring entry, 0x1C bytes.
class RingEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kSize = 0x1C;
    uint32_t time_address() const { return at(0x00); }    // int16: time stamp
    uint32_t word_address(uint32_t i) const { return at(0x00 + 2 * i); }    // three u16 values from +0 (time first)
    uint32_t x_address() const { return at(0x08); }    // float
    uint32_t y_address() const { return at(0x0C); }    // float (height)
    uint32_t z_address() const { return at(0x10); }    // float
};

class EventRing : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kSlotMask = 0x1FF;    // 512 slots
    static constexpr int32_t kQueueLast = 7;        // queues hold 8 entries

    // Sequence number of the next entry to be written (entries ever written).
    uint32_t sequence_address() const { return at(0x04); }
    int32_t sequence() const { return load<int32_t>(sequence_address()); }
    // Tested before taking the time difference of the last two entries;
    // presumably non-zero once there is a previous entry (not verified).
    uint32_t delta_enable() const { return load<uint32_t>(at(0x18)); }
    // The ring itself: 512 entries from +0x98.
    RingEntry slot(uint32_t sequence) const { return RingEntry(at(0x98) + (sequence & kSlotMask) * RingEntry::kSize); }
    // Pointers to the entry being written and the one written before it.
    uint32_t current_pointer_address() const { return at(0x3898); }
    uint32_t previous_pointer_address() const { return at(0x389C); }
    RingEntry current() const { return RingEntry(load<uint32_t>(current_pointer_address())); }
    RingEntry previous() const { return RingEntry(load<uint32_t>(previous_pointer_address())); }

    // Queue A: two float arrays and one array of sequence numbers, indexed by
    // its head; `last` is the highest valid index.
    uint32_t a_float1_address(int32_t i) const { return at(0x38C8) + 4 * static_cast<uint32_t>(i); }
    uint32_t a_float2_address(int32_t i) const { return at(0x38E8) + 4 * static_cast<uint32_t>(i); }
    int32_t a_entry(int32_t i) const { return load<int32_t>(at(0x3908) + 4 * static_cast<uint32_t>(i)); }
    int32_t a_last() const { return load<int32_t>(at(0x3928)); }
    int32_t a_head() const { return load<int32_t>(at(0x392C)); }

    // Queue B: sequence numbers, with its own last index and head.
    int32_t b_entry(int32_t i) const { return load<int32_t>(at(0x3930) + 4 * static_cast<uint32_t>(i)); }
    int32_t b_last() const { return load<int32_t>(at(0x3950)); }
    int32_t b_head() const { return load<int32_t>(at(0x3954)); }

    // 21 countdown timers, 0x10 bytes apart, the count at +0xC of each.
    static constexpr int32_t kTimerCount = 21;
    uint32_t timer_address(int32_t i) const { return at(0x3B24) + 0x10 * static_cast<uint32_t>(i) + 0x0C; }

    // Queue B's storage, for pushing (match_ring_record_sample).
    uint32_t b_entry_address(int32_t i) const { return at(0x3930) + 4 * static_cast<uint32_t>(i); }
    uint32_t b_last_address() const { return at(0x3950); }
    // Set once, when the first entry is pushed on queue B: 1 when the tracked
    // height (float at +0x24) was at least 1.2 then. Also read by the HUD.
    uint32_t first_high_flag_address() const { return at(0x3958); }

    // The tracked object's state, sampled into the ring by
    // match_ring_record_sample (meanings of the extra floats not established).
    float x() const { return load<float>(at(0x20)); }
    float y() const { return load<float>(at(0x24)); }            // height
    float z() const { return load<float>(at(0x28)); }
    float velocity_x() const { return load<float>(at(0x44)); }   // presumably the two planar velocity components
    float velocity_z() const { return load<float>(at(0x48)); }
    float value_80() const { return load<float>(at(0x50)); }
    float value_84() const { return load<float>(at(0x54)); }     // its sign change ends a rise (queue B)
    // Index of the ring slot the next sample goes to (match_track_pos: the track's end).
    uint32_t end_address() const { return at(0x08); }
    uint32_t distance_address() const { return at(0x38); }       // u16 in a word: accumulated travel
    uint32_t word_60_address() const { return at(0x3C); }        // copy of the halfword at +0x4C
    uint32_t angle_address() const { return at(0x40); }          // u16 in a word: heading of the velocity
    uint32_t halfword_76_address() const { return at(0x4C); }
};

// The queue entry `offset` places after the head of queue A, or -1 when that
// is past the last index or the entry's sequence number is already behind the
// ring's counter (queued entries name current or future sequence numbers).
int32_t queue_a_entry(EventRing ring, int32_t offset) {
    const int32_t index = wrap_add(ring.a_head(), offset);
    if (index > ring.a_last()) return -1;
    const int32_t entry = ring.a_entry(index);
    return entry >= ring.sequence() ? entry : -1;
}

}  // namespace

// match_event_get_xz: x and z of the entry with sequence number `sequence`.
void event_get_xz(uint32_t ringAddress, uint32_t sequence, uint32_t outX, uint32_t outZ) {
    const RingEntry entry = EventRing(ringAddress).slot(sequence);
    store<float>(outX, load<float>(entry.x_address()));
    store<float>(outZ, load<float>(entry.z_address()));
}

// match_event_get_xyz: x, y and z of the entry with sequence number `sequence`; the address for z is the fifth
// argument. Each coordinate is stored before the next one is read.
void event_get_xyz(uint32_t ringAddress, uint32_t sequence, uint32_t outX, uint32_t outY) {
    const RingEntry entry = EventRing(ringAddress).slot(sequence);
    store<float>(outX, load<float>(entry.x_address()));
    store<float>(outY, load<float>(entry.y_address()));
    const float z = load<float>(entry.z_address());
    store<float>(stack_argument(0), z);
}

// match_track_sample_at: the position of the sample `offset` entries past the ring's counter (x, y and z through
// the two pointers and the fifth argument). When that sample lies beyond the track's end, the track is first run
// forward by the missing samples (match_queue_extend, not in mode 15) and the end sample is read instead. Returns
// 1, or 0 when the extension failed and the ring is still not in mode 15 afterwards.
int32_t track_sample_at(uint32_t ringAddress, int32_t offset, uint32_t outX, uint32_t outY) {
    constexpr uint32_t kQueueExtend = 0x0C072A3C;    // match_queue_extend(ring, samples)
    constexpr uint32_t kEventGetXYZ = 0x0C070F50;    // match_event_get_xyz(ring, sequence, x, y, [stack] z)
    constexpr uint32_t kMode = 0x14;
    constexpr int32_t kModeReplay = 15;
    const uint32_t outZ = stack_argument(0);
    const EventRing ring(ringAddress);
    const auto track_end = [&] { return load<int32_t>(ring.end_address()); };
    const auto in_replay_mode = [&] { return load<int32_t>(ringAddress + kMode) == kModeReplay; };
    // Saved r12, r13, pr and two locals (the output pointers).
    GuestFrame frame(20);

    const int32_t wanted = wrap_add(ring.sequence(), offset);
    if (!(wanted > track_end())) {
        PushedWords pushed{outZ};
        call_game(kEventGetXYZ, ringAddress, static_cast<uint32_t>(wanted), outX, outY);
        return 1;
    }
    int32_t extended = 1;
    if (!in_replay_mode()) extended = call_game<int32_t>(kQueueExtend, ringAddress, wrap_sub(wanted, track_end()));
    {
        PushedWords pushed{outZ};
        call_game(kEventGetXYZ, ringAddress, static_cast<uint32_t>(track_end()), outX, outY);
    }
    // The mode is read again: the extension may have ended in mode 15.
    if (in_replay_mode()) return 1;
    return extended != 0 ? 1 : 0;
}

// The float of the first array of queue A at its head; 0 when the head is
// past the last index.
float queue_a_head_value1(uint32_t ringAddress) {
    const EventRing ring(ringAddress);
    if (ring.a_last() < ring.a_head()) return 0.0f;
    return load<float>(ring.a_float1_address(ring.a_head()));
}

// The same for the second float array of queue A.
float queue_a_head_value2(uint32_t ringAddress) {
    const EventRing ring(ringAddress);
    if (ring.a_last() < ring.a_head()) return 0.0f;
    return load<float>(ring.a_float2_address(ring.a_head()));
}

int32_t queue_a_peek(uint32_t ringAddress, int32_t offset) { return queue_a_entry(EventRing(ringAddress), offset); }

// Queue B `offset` places after its head: stores the height of the entry it
// refers to and returns its sequence number. When the queue has no such entry
// (past the last index, or already behind the counter) the height of the current entry
// is stored instead and -1 returned.
int32_t queue_b_peek(uint32_t ringAddress, int32_t offset, uint32_t outHeight) {
    const EventRing ring(ringAddress);
    const int32_t index = wrap_add(ring.b_head(), offset);
    if (index <= ring.b_last()) {
        const int32_t entry = ring.b_entry(index);
        if (entry >= ring.sequence()) {
            store<float>(outHeight, load<float>(ring.slot(static_cast<uint32_t>(entry)).y_address()));
            return ring.b_entry(index);    // re-read after the store, as the original does
        }
    }
    store<float>(outHeight, load<float>(ring.current().y_address()));
    return -1;
}

// Like queue_b_peek, but the index is capped at the queue's last slot and the
// result is the distance in sequence numbers from the next entry to be
// written (-1 when there is no entry).
int32_t queue_b_lead(uint32_t ringAddress, int32_t offset, uint32_t outHeight) {
    const EventRing ring(ringAddress);
    int32_t index = wrap_add(ring.b_head(), offset);
    if (index > EventRing::kQueueLast) index = EventRing::kQueueLast;
    // The original reads the entry before checking the index against the last one.
    const int32_t entry = ring.b_entry(index);
    if (index <= ring.b_last() && entry >= ring.sequence()) {
        store<float>(outHeight, load<float>(ring.slot(static_cast<uint32_t>(entry)).y_address()));
        return wrap_sub(entry, ring.sequence());    // the counter is re-read after the store
    }
    store<float>(outHeight, load<float>(ring.current().y_address()));
    return -1;
}

// match_decay_timers: counts every positive timer down by one.
void decay_timers(uint32_t ringAddress) {
    const EventRing ring(ringAddress);
    for (int32_t i = 0; i < EventRing::kTimerCount; ++i) {
        const uint32_t timer = ring.timer_address(i);
        const int32_t value = load<int32_t>(timer);
        if (value > 0) store<int32_t>(timer, value - 1);
    }
}

// match_clear_timers
void clear_timers(uint32_t ringAddress) {
    const EventRing ring(ringAddress);
    for (int32_t i = 0; i < EventRing::kTimerCount; ++i) store<int32_t>(ring.timer_address(i), 0);
}

// match_queue_a_lead: like queue_b_lead for queue A, with the entry's x and z
// as outputs. The index is capped at the queue's last slot; when there is an
// entry the result is its distance from the ring's counter, otherwise the
// current entry's x and z are stored and -1 returned.
int32_t queue_a_lead(uint32_t ringAddress, int32_t offset, uint32_t outX, uint32_t outZ) {
    constexpr uint32_t kEventGetXZ = 0x0C070F2E;   // match_event_get_xz
    const EventRing ring(ringAddress);
    int32_t index = wrap_add(ring.a_head(), offset);
    if (index > EventRing::kQueueLast) index = EventRing::kQueueLast;
    // The original reads the entry before checking the index against the last one.
    const int32_t entry = ring.a_entry(index);
    if (index <= ring.a_last() && entry >= ring.sequence()) {
        GuestFrame frame(12);   // two saved registers and pr
        call_game(kEventGetXZ, ringAddress, static_cast<uint32_t>(entry), outX, outZ);
        return wrap_sub(entry, ring.sequence());
    }
    store<float>(outX, load<float>(ring.current().x_address()));
    store<float>(outZ, load<float>(ring.current().z_address()));
    return -1;
}

// match_queue_a_find: the first entry of queue A, from its head, whose
// sequence number is at or past the ring's counter plus `offset`: its x and z
// and its distance from the counter. When the wanted sequence is past the
// ring's end (+8) or no entry qualifies, the current entry's x and z are
// stored and -1 returned.
int32_t queue_a_find(uint32_t ringAddress, int32_t offset, uint32_t outX, uint32_t outZ) {
    constexpr uint32_t kEventGetXZ = 0x0C070F2E;   // match_event_get_xz
    const EventRing ring(ringAddress);
    GuestFrame frame(20);   // four saved registers and pr
    int32_t entry = 0;
    bool searching = true;
    int32_t index = ring.a_head();
    const int32_t wanted = wrap_add(ring.sequence(), offset);
    if (wanted <= load<int32_t>(ring.end_address())) {
        while (index <= ring.a_last() && searching) {
            entry = ring.a_entry(index);
            if (entry >= wanted) {
                searching = false;
            } else {
                ++index;
            }
        }
        if (!searching) {
            call_game(kEventGetXZ, ringAddress, static_cast<uint32_t>(entry), outX, outZ);
            return wrap_sub(entry, ring.sequence());
        }
    }
    store<float>(outX, load<float>(ring.current().x_address()));
    store<float>(outZ, load<float>(ring.current().z_address()));
    return -1;
}

namespace {

// The shared tail of match_ring_record_sample (its own entry at 0C071AEA):
// pushes `sequence` on queue B, sets the first-high flag on the first push
// and advances the queue's last index, capped at kQueueLast.
void push_queue_b(const EventRing& ring, uint32_t sequence) {
    constexpr float kHighThreshold = 0x1.333330p+0f;   // 1.2, stored as 0x3F999998
    store<uint32_t>(ring.b_entry_address(load<int32_t>(ring.b_last_address())), sequence);
    if (load<int32_t>(ring.b_last_address()) == 0 && load<int8_t>(ring.first_high_flag_address()) == 0) {
        store<uint8_t>(ring.first_high_flag_address(), kHighThreshold > ring.y() ? 0 : 1);
    }
    store<int32_t>(ring.b_last_address(), load<int32_t>(ring.b_last_address()) + 1);
    if (load<int32_t>(ring.b_last_address()) > EventRing::kQueueLast) {
        store<int32_t>(ring.b_last_address(), EventRing::kQueueLast);
    }
}

}  // namespace

// match_ring_record_sample: writes the tracked object's state into the ring
// slot of its end index: position, the two extra floats, the travel
// accumulator, the heading and two copied halfwords. The planar speed is
// signed by the z velocity and advances the 16-bit travel accumulator by
// speed * 65536 / 60. When the previous sample's +0x54 value was positive and
// the new one is not (presumably the top of a rise), that previous sample's
// index is pushed on queue B.
//
// The heading comes from math_read_angle_signed, which calls the current
// object's first method; the original hands it the velocity in fr4/fr5 (and
// fr6), so the call passes the same values.
void record_sample(ContextPointer context, uint32_t ringAddress) {
    const SavedMacl savedMacl;
    constexpr uint32_t kReadAngleSigned = 0x0C10996E;
    constexpr float kMinSquaredSpeed = 0x1.AD7F28p-24f;   // ~1e-7 (0x33D6BF94)
    constexpr float kFixedOne = 65536.0f;
    constexpr float kFramesPerSecond = 60.0f;
    const EventRing ring(ringAddress);

    const RingEntry sample = ring.slot(load<uint32_t>(ring.end_address()));
    // The original's fmac: vz * vz added to the rounded vx * vx.
    const float squaredX = ring.velocity_x() * ring.velocity_x();
    const float sum = ring.velocity_z() * ring.velocity_z() + squaredX;
    float speed = kMinSquaredSpeed > sum ? 0.0f : std::sqrt(sum);

    uint32_t angle;
    {
        GuestFrame frame(20);   // two saved registers, fr15, pr and macl
        angle = call_game<uint32_t>(kReadAngleSigned, context, ring.velocity_x(), ring.velocity_z(), ring.velocity_x());
    }
    if (0.0f > ring.velocity_z()) speed = -speed;

    store<uint32_t>(ring.word_60_address(), load<uint16_t>(ring.halfword_76_address()));
    speed = speed * kFixedOne / kFramesPerSecond;
    store<uint32_t>(ring.distance_address(), (op_ftrc(speed) + load<uint32_t>(ring.distance_address())) & 0xFFFF);
    store<uint32_t>(ring.angle_address(), angle & 0xFFFF);

    store<float>(sample.x_address(), ring.x());
    store<float>(sample.y_address(), ring.y());
    store<float>(sample.z_address(), ring.z());
    store<float>(sample.address() + 0x14, ring.value_80());
    store<float>(sample.address() + 0x18, ring.value_84());
    store<uint16_t>(sample.word_address(0), static_cast<uint16_t>(load<uint32_t>(ring.distance_address())));
    store<uint16_t>(sample.word_address(1), static_cast<uint16_t>(load<uint32_t>(ring.word_60_address())));
    store<uint16_t>(sample.word_address(2), load<uint16_t>(ring.angle_address()));
    store<uint16_t>(sample.word_address(3), load<uint16_t>(ring.halfword_76_address()));

    const RingEntry previous = ring.slot(load<uint32_t>(ring.end_address()) - 1);
    if (load<float>(previous.address() + 0x18) > 0.0f && !(ring.value_84() > 0.0f)) {
        push_queue_b(ring, load<uint32_t>(ring.end_address()) - 1);
    }
}

// match_ring_pick_target: chooses the ring record's target point (x at
// +0x3964, z at +0x3968). The lead of queue A is fetched first (into
// +0x395C/+0x3960). Then the first of seven candidates - the first seven
// 16-byte timer records from +0x3B24 (x at +0, z at +8, count at +12) - whose
// count passes is taken: with
// the first-high flag clear only the last two are considered (count non-zero);
// with it set, counts above 21, 21 and 11 for the first three and non-zero for
// the others. Without a candidate the queue A lead is the target.
void pick_target(uint32_t ringAddress) {
    constexpr uint32_t kQueueALead = 0x0C071A14;   // match_queue_a_lead
    constexpr uint32_t kLeadX = 0x395C, kLeadZ = 0x3960;
    constexpr uint32_t kTargetX = 0x3964, kTargetZ = 0x3968;
    constexpr uint32_t kCandidates = 0x3B24, kCandidateSize = 16;
    constexpr uint32_t kCandidateX = 0, kCandidateZ = 8, kCandidateCount = 12;
    // Counts the first three candidates must exceed when the first-high flag is set.
    static constexpr int32_t kMinimumCounts[] = {21, 21, 11};
    const EventRing ring(ringAddress);

    {
        GuestFrame frame(20);   // four saved registers and pr
        call_game(kQueueALead, ringAddress, 0u, ringAddress + kLeadX, ringAddress + kLeadZ);
    }

    const bool firstHigh = load<int8_t>(ring.first_high_flag_address()) != 0;
    for (uint32_t i = firstHigh ? 0 : 5; i < 7; ++i) {
        const uint32_t candidate = ringAddress + kCandidates + kCandidateSize * i;
        const int32_t count = load<int32_t>(candidate + kCandidateCount);
        const bool passes = firstHigh && i < 3 ? count > kMinimumCounts[i] : count != 0;
        if (!passes) continue;
        store<float>(ringAddress + kTargetX, load<float>(candidate + kCandidateX));
        store<float>(ringAddress + kTargetZ, load<float>(candidate + kCandidateZ));
        return;
    }
    store<float>(ringAddress + kTargetX, load<float>(ringAddress + kLeadX));
    store<float>(ringAddress + kTargetZ, load<float>(ringAddress + kLeadZ));
}

// match_ring_step: counts the ring's sequence (+4) on,
// counts the timers down and moves each queue's head past an entry the
// sequence has overtaken (the last index drops to 0 when the head passes it).
// Moving queue A's head clears the byte at +0xAC of the context's +0x14 record
// when the head was 0, re-derives the first-high flag from the height queue B
// leads to (when it leads by more than 0) and marks the drops
// (match_ring_mark_drops). Finally the countdown at +0x0C clears both last indices when
// it runs out.
void ring_step(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kDecayTimers = 0x0C071E7C;   // match_decay_timers
    constexpr uint32_t kQueueBLead = 0x0C071C10;    // match_queue_b_lead
    constexpr uint32_t kResyncQueues = 0x0C071EB4;  // match_ring_mark_drops(context, ring)
    constexpr uint32_t kHeadRecord = 0x14, kHeadFlag = 0xAC;
    constexpr uint32_t kCountdown = 0x0C;
    constexpr float kHighThreshold = 0x1.333330p+0f;   // 1.2, stored as 0x3F999998
    constexpr uint32_t kAHead = 0x392C, kALast = 0x3928, kBHead = 0x3954, kBLast = 0x3950;
    const EventRing ring(ringAddress);
    GuestFrame frame(16);   // two saved registers, pr and a local height

    store<uint32_t>(ring.sequence_address(), static_cast<uint32_t>(ring.sequence()) + 1);
    call_game(kDecayTimers, ringAddress);

    const auto advance_head = [&](uint32_t headAddress, uint32_t lastAddress) {
        store<int32_t>(headAddress, load<int32_t>(headAddress) + 1);
        if (load<int32_t>(headAddress) > load<int32_t>(lastAddress)) store<int32_t>(lastAddress, 0);
    };

    const int32_t aHead = ring.a_head();
    if (aHead <= EventRing::kQueueLast && ring.sequence() > ring.a_entry(aHead)) {
        if (ring.a_head() == 0) store<uint8_t>(load<uint32_t>(context.address + kHeadRecord) + kHeadFlag, 0);
        advance_head(ringAddress + kAHead, ringAddress + kALast);
        if (call_game<int32_t>(kQueueBLead, ringAddress, 0u, frame[0]) > 0) {
            store<uint8_t>(ring.first_high_flag_address(), kHighThreshold > load<float>(frame[0]) ? 0 : 1);
        }
        call_game(kResyncQueues, context, ringAddress);
    }

    const int32_t bHead = ring.b_head();
    if (bHead <= EventRing::kQueueLast && ring.sequence() > ring.b_entry(bHead)) {
        advance_head(ringAddress + kBHead, ringAddress + kBLast);
    }

    if (load<int32_t>(ringAddress + kCountdown) > 0) {
        const int32_t remaining = load<int32_t>(ringAddress + kCountdown) - 1;
        store<int32_t>(ringAddress + kCountdown, remaining);
        if (remaining == 0) {
            store<int32_t>(ringAddress + kALast, 0);
            store<int32_t>(ringAddress + kBLast, 0);
        }
    }
}

// match_ring_frame: the ring record's per-frame update. Counts
// the frame (+0x38B8), clears the byte at +0x38C4 and, unless the sequence is
// 1, keeps last frame's first-high flag (+0x3959). In mode 15 (+0x14) the ring
// only steps while the sequence is behind the end (storing the remaining
// distance at +0x38BC); once caught up, a set restart word (+0x18) is cleared
// along with both queues (entries, last indices; a zero head becomes 7).
// Otherwise the track is marked (match_ring_mark_track) and stepped. Then the current
// and previous entry pointers follow the sequence, the events are handled
// (match_ring_handle_events), the target is picked and the byte at +0 is copied to +1.
void ring_frame(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kRingStep = 0x0C072AF2;       // match_ring_step(context, ring)
    constexpr uint32_t kMarkTrack = 0x0C072C90;      // match_ring_mark_track(context, ring)
    constexpr uint32_t kHandleEvents = 0x0C072FAE;   // match_ring_handle_events(context, ring)
    constexpr uint32_t kPickTarget = 0x0C07290C;     // match_ring_pick_target(ring)
    constexpr uint32_t kFrames = 0x38B8, kFrameByte = 0x38C4, kRemaining = 0x38BC;
    constexpr uint32_t kFlagCopy = 0x3959;
    constexpr uint32_t kMode = 0x14, kRestart = 0x18;
    constexpr int32_t kModeReplay = 15;
    constexpr uint32_t kAEntries = 0x3908, kBEntries = 0x3930, kQueueBytes = 32;
    constexpr uint32_t kAHead = 0x392C, kALast = 0x3928, kBHead = 0x3954, kBLast = 0x3950;
    constexpr int32_t kEmptyHead = 7;
    const EventRing ring(ringAddress);
    const SavedMacl savedMacl;
    GuestFrame frame(16);   // two saved registers, pr and MACL

    store<uint32_t>(ringAddress + kFrames, load<uint32_t>(ringAddress + kFrames) + 1);
    store<uint8_t>(ringAddress + kFrameByte, 0);
    if (ring.sequence() != 1) store<int8_t>(ringAddress + kFlagCopy, load<int8_t>(ring.first_high_flag_address()));

    if (load<int32_t>(ringAddress + kMode) == kModeReplay) {
        if (ring.sequence() < load<int32_t>(ring.end_address())) {
            call_game(kRingStep, context, ringAddress);
            store<uint32_t>(ringAddress + kRemaining,
                            load<uint32_t>(ring.end_address()) - static_cast<uint32_t>(ring.sequence()));
        } else if (load<uint32_t>(ringAddress + kRestart) != 0) {
            store<uint32_t>(ringAddress + kRestart, 0);
            for (uint32_t offset = 0; offset < kQueueBytes; offset += 4) {
                store<uint32_t>(ringAddress + kAEntries + offset, 0);
                store<uint32_t>(ringAddress + kBEntries + offset, 0);
            }
            store<int32_t>(ringAddress + kALast, 0);
            if (load<int32_t>(ringAddress + kAHead) == 0) store<int32_t>(ringAddress + kAHead, kEmptyHead);
            store<int32_t>(ringAddress + kBLast, 0);
            if (load<int32_t>(ringAddress + kBHead) == 0) store<int32_t>(ringAddress + kBHead, kEmptyHead);
        }
    } else {
        call_game(kMarkTrack, context, ringAddress);
        call_game(kRingStep, context, ringAddress);
    }

    const uint32_t sequence = static_cast<uint32_t>(ring.sequence());
    store<uint32_t>(ring.previous_pointer_address(), ring.slot(sequence - 1).address());
    store<uint32_t>(ring.current_pointer_address(), ring.slot(static_cast<uint32_t>(ring.sequence())).address());
    call_game(kHandleEvents, context, ringAddress);
    call_game(kPickTarget, ringAddress);
    store<int8_t>(ringAddress + 1, load<int8_t>(ringAddress));
}

// match_ring_handle_events: handles the ring record's events stamped with the
// current sequence. Each 20-byte event (from +0x39B4, count at +0x3B08)
// becomes the current one (copied to +0x3AF4, the previous kind word kept at
// +0x3B22) and sets the kind word at +0x3B20: 8/16/32/64 for kinds 1/2/3/4,
// +128 when its second byte is 1, then +1 (with sound effect 250 on a pending
// one-shot at +0x398C), +2, or cleared by its third byte. A sound queued for
// the current sequence (+0x3994) plays when the one-shot is pending - 252,
// 250 or 280 by the word at +0x3C80 - and is then cleared to -2. Ends in
// 0C0D777E.
void handle_events(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kEvents = 0x39B4, kEventSize = 20, kEventCount = 0x3B08;
    constexpr uint32_t kEventSequence = 4, kEventKind = 0, kEventFlag = 1, kEventStep = 2;
    constexpr uint32_t kCurrentEvent = 0x3AF4;
    constexpr uint32_t kKindWord = 0x3B20, kPreviousKindWord = 0x3B22;
    constexpr uint32_t kOneShot = 0x398C;           // s8: 1 while a sound is pending
    constexpr uint32_t kQueuedSequence = 0x3994;    // -2: none
    constexpr uint32_t kQueuedSound = 0x3C80;
    constexpr uint32_t kPlaySoundEffect = 0x0C11603E;   // snd_play_se_command_2(effect)
    constexpr uint32_t kFinish = 0x0C0D777E;            // 0C0D777E(context)
    constexpr uint32_t kStepSound = 250;
    constexpr int16_t kFlagBonus = 128;
    const EventRing ring(ringAddress);
    const auto kind_word = [&] { return load<int16_t>(ringAddress + kKindWord); };
    const auto set_kind_word = [&](int32_t value) {
        store<int16_t>(ringAddress + kKindWord, static_cast<int16_t>(value));
    };
    const auto one_shot_pending = [&] { return load<int8_t>(ringAddress + kOneShot) == 1; };

    {
        GuestFrame frame(28);   // six saved registers and pr
        for (int32_t i = 0; i < load<int8_t>(ringAddress + kEventCount); ++i) {
            const uint32_t event = ringAddress + kEvents + kEventSize * static_cast<uint32_t>(i);
            if (load<int32_t>(event + kEventSequence) != ring.sequence()) continue;
            store<int16_t>(ringAddress + kPreviousKindWord, kind_word());
            copy_struct_words(ringAddress + kCurrentEvent, event, kEventSize);
            switch (load<int8_t>(event + kEventKind)) {
                case 1: set_kind_word(8); break;
                case 3: set_kind_word(32); break;
                case 2: set_kind_word(16); break;
                case 4: set_kind_word(64); break;
                default: break;
            }
            if (load<int8_t>(event + kEventFlag) == 1) set_kind_word(kind_word() + kFlagBonus);
            const int8_t step = load<int8_t>(event + kEventStep);
            if (step == 1) {
                set_kind_word(kind_word() + 1);
                if (one_shot_pending()) {
                    call_game(kPlaySoundEffect, kStepSound);
                    store<int8_t>(ringAddress + kOneShot, 0);
                }
            } else if (step == 2) {
                set_kind_word(kind_word() + 2);
            } else if (load<int8_t>(event + kEventStep) == 3) {
                set_kind_word(0);
            }
        }

        if (load<int32_t>(ringAddress + kQueuedSequence) == ring.sequence()) {
            if (one_shot_pending()) {
                store<int8_t>(ringAddress + kOneShot, 0);
                uint32_t sound = 0;
                switch (load<int32_t>(ringAddress + kQueuedSound)) {
                    case 1: sound = 252; break;
                    case 2: sound = kStepSound; break;
                    case 3:
                    case 4: sound = 280; break;
                    default: break;
                }
                if (sound != 0) call_game(kPlaySoundEffect, sound);
            }
            store<int32_t>(ringAddress + kQueuedSequence, -2);
        }
    }
    // The original jumps to the finishing routine after popping its frame.
    tail_call_game(kFinish, context);
}

// match_queue_a_push: appends `sequence` to queue A (the last index capped at
// 7), marks the drops when the queue's head is 0 and records the tracked
// object's two planar velocity components for the new last index.
void queue_a_push(ContextPointer context, uint32_t ringAddress, uint32_t sequence) {
    constexpr uint32_t kMarkDrops = 0x0C071EB4;    // match_ring_mark_drops(context, ring)
    constexpr uint32_t kAEntries = 0x3908, kALast = 0x3928;
    const EventRing ring(ringAddress);
    const auto last = [&] { return load<int32_t>(ringAddress + kALast); };
    GuestFrame frame(12);   // two saved registers and pr

    store<uint32_t>(ringAddress + kAEntries + 4 * static_cast<uint32_t>(last()), sequence);
    store<int32_t>(ringAddress + kALast, last() + 1);
    if (last() > EventRing::kQueueLast) store<int32_t>(ringAddress + kALast, EventRing::kQueueLast);
    if (ring.a_head() == 0) call_game(kMarkDrops, context, ringAddress);
    if (last() > EventRing::kQueueLast) return;
    store<float>(ring.a_float1_address(last()), ring.velocity_x());
    store<float>(ring.a_float2_address(last()), ring.velocity_z());
}

// match_ring_mark_track: outside mode 15, either takes over a changed word
// (+0x38A4 follows +0x38A0, with the byte at +0x38C4 set) or, when it did not
// change, extends the track by 30 samples (match_queue_extend).
void mark_track(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kMode = 0x14, kSource = 0x38A0, kCopy = 0x38A4, kChanged = 0x38C4;
    constexpr uint32_t kExtendTrack = 0x0C072A3C;  // match_queue_extend(context, ring, samples)
    constexpr int32_t kModeReplay = 15;
    constexpr uint32_t kExtension = 30;
    if (load<int32_t>(ringAddress + kMode) == kModeReplay) return;
    if (load<uint32_t>(ringAddress + kCopy) != load<uint32_t>(ringAddress + kSource)) {
        store<uint8_t>(ringAddress + kChanged, 1);
        store<uint32_t>(ringAddress + kCopy, load<uint32_t>(ringAddress + kSource));
        return;
    }
    call_game(kExtendTrack, context, ringAddress, kExtension);
}

// match_ring_reset_events: resets the event state of the ring record to a
// single event. With a zero kind word the current-event values are cleared;
// otherwise the current event is kept as event 0 (its position, the two bytes
// widened into +0x3B18/+0x3B1C) and the rest of the queued state is reset to
// "none".
void reset_events(uint32_t ringAddress) {
    constexpr uint32_t kKindWord = 0x3B20, kPreviousKindWord = 0x3B22;
    constexpr uint32_t kEvents = 0x39B4, kEventCount = 0x3B08, kCurrentEvent = 0x3AF4, kEventSize = 20;
    constexpr uint32_t kCurrentPosition = 0x3AFC, kKeptPosition = 0x3B0C;   // three floats each
    constexpr uint32_t kCurrentByteA = 0x3AF4, kCurrentByteB = 0x3AF5;
    constexpr uint32_t kWordA = 0x3B18, kWordB = 0x3B1C;
    constexpr uint32_t kFirstEventByte2 = 0x39B6;
    constexpr int32_t kNone = -2, kUnset = -1;

    store<int32_t>(ringAddress + 0x3978, kNone);
    store<int32_t>(ringAddress + 0x396C, kNone);
    store<int32_t>(ringAddress + 0x397C, kUnset);
    store<uint8_t>(ringAddress + 0x3C90, 0);
    if (load<int16_t>(ringAddress + kKindWord) == 0) {
        for (uint32_t axis = 3; axis-- > 0;) store<float>(ringAddress + kKeptPosition + 4 * axis, 0.0f);
        store<int16_t>(ringAddress + kPreviousKindWord, 0);
        store<int16_t>(ringAddress + kKindWord, 0);
        store<int32_t>(ringAddress + kWordB, 0);
        store<int32_t>(ringAddress + kWordA, 0);
        store<uint8_t>(ringAddress + kFirstEventByte2, 0);
    } else {
        for (uint32_t axis = 0; axis < 3; ++axis) {
            const float value = load<float>(ringAddress + kCurrentPosition + 4 * axis);
            store<float>(ringAddress + kKeptPosition + 4 * axis, value);
        }
        store<int32_t>(ringAddress + kWordA, load<int8_t>(ringAddress + kCurrentByteA));
        store<int32_t>(ringAddress + kWordB, load<int8_t>(ringAddress + kCurrentByteB));
        copy_struct_words(ringAddress + kEvents, ringAddress + kCurrentEvent, kEventSize);
    }
    store<uint8_t>(ringAddress + kEventCount, 1);
    store<int32_t>(ringAddress + 0x39B8, kUnset);
    store<int32_t>(ringAddress + 0x3994, kNone);
    store<int32_t>(ringAddress + 0x3990, kNone);
    store<int32_t>(ringAddress + 0x3998, kNone);
    store<uint32_t>(ringAddress + 0x3C80, 0);
}

// match_ring_set_owner: makes `owner` the ring record's owner (+0x38A8; -2 is
// none). The previous owner is kept at +0x38AC when it changes, and at +0x38B0
// while the word at +0x3970 names someone; that word takes +0x3974 when the
// owner changes while the byte at +0x3C90 is 1, or becomes -2 while that byte
// is 0. +0x38C0 keeps the owner seen on entry, +0x38B8/+0x38BC restart (0,
// -1) and +0x38B4 is the new owner / 11 (game division), unless it is none.
void set_owner(uint32_t ringAddress, int32_t owner) {
    constexpr uint32_t kOwner = 0x38A8, kPreviousOwner = 0x38AC, kKeptOwner = 0x38B0, kOwnerGroup = 0x38B4;
    constexpr uint32_t kFrames = 0x38B8, kRemaining = 0x38BC, kEntryOwner = 0x38C0;
    constexpr uint32_t kPending = 0x3970, kPendingSource = 0x3974, kPendingMode = 0x3C90;
    constexpr int32_t kNone = -2, kGroupSize = 11;
    const auto current = [&] { return load<int32_t>(ringAddress + kOwner); };

    if (current() != owner && load<int8_t>(ringAddress + kPendingMode) == 1) {
        store<uint32_t>(ringAddress + kPending, load<uint32_t>(ringAddress + kPendingSource));
    } else if (load<int8_t>(ringAddress + kPendingMode) == 0) {
        store<int32_t>(ringAddress + kPending, kNone);
    }
    if (load<int32_t>(ringAddress + kPending) != kNone) store<int32_t>(ringAddress + kKeptOwner, current());
    store<int32_t>(ringAddress + kEntryOwner, current());
    if (current() != owner) store<int32_t>(ringAddress + kPreviousOwner, current());
    store<int32_t>(ringAddress + kOwner, owner);
    store<uint32_t>(ringAddress + kFrames, 0);
    store<int32_t>(ringAddress + kRemaining, -1);
    if (current() != kNone) store<int32_t>(ringAddress + kOwnerGroup, game_div(current(), kGroupSize));
}

// match_event_clear: clears the ring record for a new track (mode 15, both
// queues emptied - queue A's first entry is 511 - and the flags cleared),
// sets the owner (match_ring_set_owner with `owner`), zeroes the tracked
// velocities and the word at +0x4C, copies the zero velocity into queue A's
// first slot and records the first sample. The state byte at +0 goes 1, then 2.
void event_clear(ContextPointer context, uint32_t ringAddress, int32_t owner) {
    constexpr uint32_t kSetOwner = 0x0C07126E;       // match_ring_set_owner(ring, owner)
    constexpr uint32_t kRecordSample = 0x0C07280C;   // match_ring_record_sample(context, ring)
    constexpr uint32_t kState = 0x00, kByte28 = 0x1C, kMode = 0x14, kRestart = 0x18;
    constexpr uint32_t kAEntries = 0x3908, kBEntries = 0x3930, kQueueBytes = 32;
    constexpr uint32_t kAHead = 0x392C, kALast = 0x3928, kBHead = 0x3954, kBLast = 0x3950;
    constexpr uint32_t kWord76 = 0x4C, kWord3C84 = 0x3C84;
    constexpr int32_t kModeReplay = 15;
    constexpr uint32_t kFirstAEntry = 511;
    const EventRing ring(ringAddress);

    {
        GuestFrame frame(12);   // two saved registers and pr
        store<uint8_t>(ringAddress + kByte28, 0);
        store<uint8_t>(ringAddress + kState, 1);
        store<int32_t>(ringAddress + kMode, kModeReplay);
        store<uint32_t>(ringAddress + kRestart, 0);
        for (uint32_t offset = 0; offset <= kQueueBytes - 4; offset += 4) {
            store<uint32_t>(ringAddress + kAEntries + offset, 0);
            store<uint32_t>(ringAddress + kBEntries + offset, 0);
        }
        store<uint32_t>(ringAddress + kAHead, 0);
        store<uint32_t>(ringAddress + kALast, 0);
        store<uint32_t>(ringAddress + kAEntries, kFirstAEntry);
        store<uint32_t>(ringAddress + kBHead, 0);
        store<uint32_t>(ringAddress + kBLast, 0);
        store<uint8_t>(ring.first_high_flag_address(), 0);
        call_game(kSetOwner, ringAddress, static_cast<uint32_t>(owner));
    }
    store<float>(ringAddress + 0x54, 0.0f);
    store<float>(ringAddress + 0x50, 0.0f);
    store<float>(ringAddress + 0x44, 0.0f);
    store<float>(ringAddress + 0x48, 0.0f);
    store<uint32_t>(ringAddress + kWord76, 0);
    store<float>(ring.a_float1_address(0), ring.velocity_x());
    store<float>(ring.a_float2_address(0), ring.velocity_z());
    store<uint32_t>(ringAddress + kWord3C84, 0);
    store<uint8_t>(ringAddress + kState, 2);
    // The original jumps to the sample recorder after popping its frame.
    tail_call_game(kRecordSample, context, ringAddress);
}

// match_ring_restart_samples: records a sample, copies the second ring slot
// over the first (mem_copy_words_then_low_bytes, 28 bytes) and points the previous
// and current entries at the first and the second.
void restart_samples(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kRecordSample = 0x0C07280C;   // match_ring_record_sample(context, ring)
    constexpr uint32_t kCopyWords = 0x0C10CDD0;      // mem_copy_words_then_low_bytes(destination, source, bytes)
    const EventRing ring(ringAddress);
    GuestFrame frame(12);   // one saved register, pr and a local
    call_game(kRecordSample, context, ringAddress);
    const uint32_t first = ring.slot(0).address(), second = ring.slot(1).address();
    call_game(kCopyWords, first, second, RingEntry::kSize);   // destination, source
    store<uint32_t>(ring.previous_pointer_address(), first);
    store<uint32_t>(ring.current_pointer_address(), second);
}

// match_ring_reset_all: match_ring_reset_events, then the kept current-event
// values and kind words cleared, the words at +0x39A0/+0x39A4 set to none and
// the one-shot bytes at +0x398C/+0x398D set.
void reset_all_events(uint32_t ringAddress) {
    constexpr uint32_t kResetEvents = 0x0C073494;    // match_ring_reset_events(ring)
    constexpr uint32_t kKeptPosition = 0x3B0C, kKindWord = 0x3B20, kPreviousKindWord = 0x3B22;
    constexpr uint32_t kWordA = 0x3B18, kWordB = 0x3B1C;
    constexpr int32_t kNone = -2;
    {
        GuestFrame frame(8);   // one saved register and pr
        call_game(kResetEvents, ringAddress);
    }
    for (uint32_t axis = 3; axis-- > 0;) store<float>(ringAddress + kKeptPosition + 4 * axis, 0.0f);
    store<int16_t>(ringAddress + kPreviousKindWord, 0);
    store<int16_t>(ringAddress + kKindWord, 0);
    store<int32_t>(ringAddress + kWordB, 0);
    store<int32_t>(ringAddress + kWordA, 0);
    store<int32_t>(ringAddress + 0x39A4, kNone);
    store<int32_t>(ringAddress + 0x39A0, kNone);
    store<uint8_t>(ringAddress + 0x398D, 1);
    store<uint8_t>(ringAddress + 0x398C, 1);
}

// match_start_event_side: starts the ring record for `side`: its team's player at
// +0x318 becomes the owner (and the entry owner), the group and frame count
// restart, a first event is begun at the position of the context's +0x18
// record (match_begin_event_track, with 0.11408) and inserted with zero values
// (match_ring_launch), the word behind the context's +0x38 is copied to +0x3C88
// and +0x3C8C, and 0C0D7754 finishes.
void start_side(ContextPointer context, uint32_t ringAddress, uint32_t side) {
    constexpr uint32_t kTeamOwner = 0x318;
    constexpr uint32_t kOwner = 0x38A8, kEntryOwner = 0x38C0, kOwnerGroup = 0x38B4, kFrames = 0x38B8;
    constexpr uint32_t kPositionRecord = 0x18, kSourceWordPointer = 0x38;
    constexpr uint32_t kBeginEvent = 0x0C070E30;     // match_begin_event_track(context, ring, x, height, z)
    constexpr uint32_t kInsertEvent = 0x0C070FA8;    // match_ring_launch(context, ring, three words, three floats)
    constexpr uint32_t kFinish = 0x0C0D7754;         // 0C0D7754()
    constexpr float kStartHeight = 0x1.D3458Cp-4f;   // 0.11408 (0x3DE9A2C6)
    {
        GuestFrame frame(16);   // one saved register, fr15, pr and a local
        const uint32_t owner = load<uint32_t>(MatchContext(context).team(side) + kTeamOwner);
        store<uint32_t>(ringAddress + kOwner, owner);
        store<uint32_t>(ringAddress + kEntryOwner, owner);
        store<int32_t>(ringAddress + kOwnerGroup, -2);
        store<uint32_t>(ringAddress + kFrames, 0);
        const uint32_t position = load<uint32_t>(context.address + kPositionRecord);
        call_game(kBeginEvent, context, ringAddress, load<float>(position + 28), kStartHeight,
                  load<float>(position + 32));
        call_game(kInsertEvent, context, ringAddress, load<uint32_t>(ringAddress + kOwner), 0u, 0u, 0.0f, 0.0f, 0.0f);
        const uint32_t word = load<uint32_t>(load<uint32_t>(context.address + kSourceWordPointer));
        store<uint32_t>(ringAddress + 0x3C8C, word);
        store<uint32_t>(ringAddress + 0x3C88, word);
    }
    // The original jumps to the finishing routine after popping its frame.
    tail_call_game(kFinish);
}

// match_ring_launch: sets the tracked object off again. It clears the stop
// flag, sets the state byte to 1 (3 while the context's +0x08 record has a
// player at +0x3C), mode +0x14 = 0 and +0x18 = 1, empties both queues (the
// copy of the high flag at +0x3959 keeps its old value, the flag itself is
// set again from the current entry's height against 1.2), makes `owner` the
// owner and stores the launch: speed (at most 40) split by the binary angle
// into +0x54 (sin) and +0x50 (|cos|), the two spins clamped to [-15, 15] at
// +0x44/+0x48 (also queue A's first floats) and the 16-bit word at +0x4C.
// After a sample is recorded, +0x3C8C keeps the old +0x3C88, which takes the
// kind-table entry of the owner's action (the first entry without an owner);
// the timers are cleared, the track simulated (match_queue_reset) and a target
// picked.
void launch(ContextPointer context, uint32_t ringAddress, int32_t owner, uint32_t word, uint32_t angle, float speed,
            float spinA, float spinB) {
    constexpr uint32_t kSetOwner = 0x0C07126E;       // match_ring_set_owner(ring, owner)
    constexpr uint32_t kRecordSample = 0x0C07280C;   // match_ring_record_sample(context, ring)
    constexpr uint32_t kClearTimers = 0x0C071E9C;    // match_clear_timers(ring)
    constexpr uint32_t kQueueReset = 0x0C072BDC;     // match_queue_reset(context, ring)
    constexpr uint32_t kPickTarget = 0x0C07290C;     // match_ring_pick_target(ring)
    constexpr uint32_t kStateByte = 0x00, kMode = 0x14, kWord18 = 0x18, kStop = 0x1C;
    constexpr uint32_t kVelocityAcross = 0x50, kVelocityAlong = 0x54;   // floats: |cos| and sin parts
    constexpr uint32_t kSpinA = 0x44, kSpinB = 0x48, kWord4C = 0x4C;
    constexpr uint32_t kAEntries = 0x3908, kBEntries = 0x3930, kQueueBytes = 32;
    constexpr uint32_t kAHead = 0x392C, kALast = 0x3928, kBHead = 0x3954, kBLast = 0x3950;
    constexpr uint32_t kOldHighFlag = 0x3959, kKindEntry = 0x3C88, kOldKindEntry = 0x3C8C, kByte3C91 = 0x3C91;
    constexpr uint32_t kFirstAEntry = 511;
    constexpr uint32_t kSideRecord = 0x08, kSidePlayer = 0x3C, kPlayerAction = 0x44, kKindTable = 0x38;
    constexpr int32_t kNone = -2;
    constexpr uint8_t kStateMoving = 1, kStateWithPlayer = 3;
    constexpr float kHighThreshold = 0x1.333330p+0f;    // 1.2 as the game stores it (0x3F999998)
    constexpr float kMaxSpeed = 40.0f, kMaxSpin = 15.0f;
    const EventRing ring(ringAddress);
    const MatchContext match(context);
    // Saved r10..r13, fr13..fr15, pr and 16 bytes of locals.
    GuestFrame frame(48);

    store<uint8_t>(ringAddress + kStop, 0);
    store<uint8_t>(ringAddress + kStateByte, kStateMoving);
    store<uint32_t>(ringAddress + kMode, 0);
    store<uint32_t>(ringAddress + kWord18, 1);
    for (uint32_t offset = 0; offset <= kQueueBytes - 4; offset += 4) {
        store<uint32_t>(ringAddress + kAEntries + offset, 0);
        store<uint32_t>(ringAddress + kBEntries + offset, 0);
    }
    store<uint32_t>(ringAddress + kAHead, 0);
    store<uint32_t>(ringAddress + kALast, 0);
    store<uint32_t>(ringAddress + kAEntries, kFirstAEntry);
    store<uint32_t>(ringAddress + kBHead, 0);
    store<uint32_t>(ringAddress + kBLast, 0);
    store<int8_t>(ringAddress + kOldHighFlag, load<int8_t>(ring.first_high_flag_address()));
    const float height = load<float>(load<uint32_t>(ring.current_pointer_address()) + 0x0C);
    store<uint8_t>(ring.first_high_flag_address(), kHighThreshold > height ? 0 : 1);
    call_game(kSetOwner, ringAddress, owner);

    if (speed > kMaxSpeed) speed = kMaxSpeed;
    const math::SineCosine direction = math::fsca_sin_cos(angle);
    store<float>(ringAddress + kVelocityAlong, direction.sin * speed);
    store<float>(ringAddress + kVelocityAcross, std::fabs(direction.cos * speed));
    const auto clamp_spin = [&](float spin) {
        return -kMaxSpin > spin ? -kMaxSpin : spin > kMaxSpin ? kMaxSpin : spin;
    };
    store<float>(ringAddress + kSpinA, clamp_spin(spinA));
    store<float>(ringAddress + kSpinB, clamp_spin(spinB));
    store<uint32_t>(ringAddress + kWord4C, word & 0xFFFF);
    store<float>(ring.a_float1_address(0), load<float>(ringAddress + kSpinA));
    store<float>(ring.a_float2_address(0), load<float>(ringAddress + kSpinB));

    const bool withPlayer = load<int32_t>(load<uint32_t>(context.address + kSideRecord) + kSidePlayer) != kNone;
    store<uint8_t>(ringAddress + kStateByte, withPlayer ? kStateWithPlayer : kStateMoving);
    call_game(kRecordSample, context, ringAddress);
    store<uint32_t>(ringAddress + kOldKindEntry, load<uint32_t>(ringAddress + kKindEntry));
    uint32_t kindEntry;
    if (owner != kNone) {
        const int16_t action = load<int16_t>(match.player(static_cast<uint32_t>(owner)) + kPlayerAction);
        kindEntry = load<uint32_t>(load<uint32_t>(context.address + kKindTable) + 4 * static_cast<uint32_t>(action));
    } else {
        kindEntry = load<uint32_t>(load<uint32_t>(context.address + kKindTable));
    }
    store<uint32_t>(ringAddress + kKindEntry, kindEntry);
    store<uint8_t>(ringAddress + kByte3C91, 0);
    call_game(kClearTimers, ringAddress);
    call_game(kQueueReset, context, ringAddress);
    call_game(kPickTarget, ringAddress);
}

// match_queue_extend: runs the object forward by up to `samples` more samples
// (one round of match_queue_reset's loop each: extend the track, push the end
// on queue A when a stop came up, step the object, record a sample), stopping
// early in mode 15. Returns 1, or 0 without doing anything when the track
// would grow past 511 samples.
int32_t queue_extend(ContextPointer context, uint32_t ringAddress, int32_t samples) {
    constexpr uint32_t kExtendOnce = 0x0C072130;     // match_ring_update_object_velocity(context, ring)
    constexpr uint32_t kQueueAPush = 0x0C07196A;     // match_queue_a_push(context, ring, sequence)
    constexpr uint32_t kStepObject = 0x0C072D70;     // match_step_moving_object(context, object)
    constexpr uint32_t kRecordSample = 0x0C07280C;   // match_ring_record_sample(context, ring)
    constexpr uint32_t kMode = 0x14, kStop = 0x1C;
    constexpr int32_t kModeReplay = 15, kMaxLength = 511;
    const EventRing ring(ringAddress);
    const auto end = [&] { return load<int32_t>(ring.end_address()); };
    if (static_cast<int32_t>(static_cast<uint32_t>(end()) + static_cast<uint32_t>(samples) -
                             static_cast<uint32_t>(ring.sequence())) > kMaxLength) {
        return 0;
    }
    // Saved r11..r13, pr and the remaining count.
    GuestFrame frame(20);
    for (uint32_t remaining = static_cast<uint32_t>(samples);
         load<int32_t>(ringAddress + kMode) != kModeReplay && remaining-- != 0;) {
        call_game(kExtendOnce, context, ringAddress);
        if (load<int8_t>(ringAddress + kStop) != 0) {
            call_game(kQueueAPush, context, ringAddress, load<uint32_t>(ring.end_address()));
            store<uint8_t>(ringAddress + kStop, 0);
        }
        call_game(kStepObject, context, ringAddress);
        call_game(kRecordSample, context, ringAddress);
    }
    return 1;
}

// match_queue_reset: restarts the ring at sequence 1 and then runs the
// object forward until the track is complete: while not in mode 15, no stop
// requested (+0x1C) and the end index (+8) at most 511, each round extends
// the track (match_ring_update_object_velocity), pushes the end on queue A when a stop came up
// with queue B empty, steps the object and records a sample. A pending stop
// is pushed afterwards; a track shorter than 60 samples is then extended to
// 60 (match_queue_extend).
void queue_reset(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kExtendOnce = 0x0C072130;     // match_ring_update_object_velocity(context, ring)
    constexpr uint32_t kQueueAPush = 0x0C07196A;     // match_queue_a_push(context, ring, sequence)
    constexpr uint32_t kStepObject = 0x0C072D70;     // match_step_moving_object(context, object)
    constexpr uint32_t kRecordSample = 0x0C07280C;   // match_ring_record_sample(context, ring)
    constexpr uint32_t kExtendTrack = 0x0C072A3C;    // match_queue_extend(context, ring, samples)
    constexpr uint32_t kMode = 0x14, kStop = 0x1C, kWord0C = 0x0C, kWord10 = 0x10, kWord3C84 = 0x3C84;
    constexpr uint32_t kBLast = 0x3950;
    constexpr int32_t kModeReplay = 15, kMaxEnd = 511, kMinSamples = 60;
    const EventRing ring(ringAddress);
    const auto end = [&] { return load<int32_t>(ring.end_address()); };
    const auto stop_requested = [&] { return load<int8_t>(ringAddress + kStop) != 0; };
    const auto push_end = [&] {
        call_game(kQueueAPush, context, ringAddress, load<uint32_t>(ring.end_address()));
        store<uint8_t>(ringAddress + kStop, 0);
    };

    {
        GuestFrame frame(16);   // three saved registers and pr
        store<uint32_t>(ring.sequence_address(), 1);
        store<uint32_t>(ring.end_address(), 1);
        store<uint32_t>(ringAddress + kWord0C, 0);
        store<uint32_t>(ringAddress + kWord10, 0);
        store<uint32_t>(ringAddress + kWord3C84, 0);
        while (load<int32_t>(ringAddress + kMode) != kModeReplay && !stop_requested() && !(end() > kMaxEnd)) {
            call_game(kExtendOnce, context, ringAddress);
            if (stop_requested() && load<int32_t>(ringAddress + kBLast) < 1) push_end();
            call_game(kStepObject, context, ringAddress);
            call_game(kRecordSample, context, ringAddress);
        }
        if (stop_requested()) push_end();
        if (load<int32_t>(ringAddress + kMode) == kModeReplay || end() >= kMinSamples) return;
    }
    // The original branches into the extension after popping its frame.
    call_game(kExtendTrack, context, ringAddress, static_cast<uint32_t>(kMinSamples - end()));
}

// match_begin_event_track: begins a new track at (x, y, z): resets all events, clears
// two words of the context's +0x08 record (+0x78 = -2, +0x6C = 0), starts the
// first entry (match_event_init_entry), sets +0x38A0/+0x38A4 to 1/0, empties
// both queues (queue A's first entry 511) and their flags, restarts the
// samples, resets the goal net and the slots of the record at 0C2E1F50, and
// ends in player_init_lane_entries_alias.
void begin_track(ContextPointer context, uint32_t ringAddress, float x, float y, float z) {
    constexpr uint32_t kResetAll = 0x0C073450;       // match_ring_reset_all(ring)
    constexpr uint32_t kInitEntry = 0x0C072084;      // match_event_init_entry(ring, x, y, z)
    constexpr uint32_t kRestartSamples = 0x0C072ABC; // match_ring_restart_samples(context, ring)
    constexpr uint32_t kGoalNetReset = 0x0C0CB07C;   // goal_net_reset()
    constexpr uint32_t kNoop = 0x0C116B84;           // match_event_track_hook_noop(0)
    constexpr uint32_t kClearSlots = 0x0C0CC0AC;     // util_clear_slots(slots)
    constexpr uint32_t kSlotsPointer = 0x0C2E1F50;
    constexpr uint32_t kFinish = 0x0C08EADC;         // player_init_lane_entries_alias()
    constexpr uint32_t kSideRecord = 0x08, kSideWord78 = 0x78, kSideWord6C = 0x6C;
    constexpr uint32_t kAEntries = 0x3908, kBEntries = 0x3930, kQueueBytes = 32;
    constexpr uint32_t kAHead = 0x392C, kALast = 0x3928, kBHead = 0x3954, kBLast = 0x3950;
    constexpr uint32_t kFirstAEntry = 511;
    const EventRing ring(ringAddress);
    {
        GuestFrame frame(28);   // two saved registers, pr and 16 bytes of locals
        call_game(kResetAll, ringAddress);
        store<int32_t>(load<uint32_t>(context.address + kSideRecord) + kSideWord78, -2);
        store<uint32_t>(load<uint32_t>(context.address + kSideRecord) + kSideWord6C, 0);
        call_game(kInitEntry, ringAddress, x, y, z);
        store<uint32_t>(ringAddress + 0x38A0, 1);
        store<uint32_t>(ringAddress + 0x38A4, 0);
        for (uint32_t offset = 0; offset <= kQueueBytes - 4; offset += 4) {
            store<uint32_t>(ringAddress + kAEntries + offset, 0);
            store<uint32_t>(ringAddress + kBEntries + offset, 0);
        }
        store<uint32_t>(ringAddress + kAHead, 0);
        store<uint32_t>(ringAddress + kALast, 0);
        store<uint32_t>(ringAddress + kAEntries, kFirstAEntry);
        store<uint32_t>(ringAddress + kBHead, 0);
        store<uint32_t>(ringAddress + kBLast, 0);
        store<uint8_t>(ringAddress + 0x3959, 0);
        store<uint8_t>(ring.first_high_flag_address(), 0);
        call_game(kRestartSamples, context, ringAddress);
        call_game(kGoalNetReset);
        call_game(kNoop, 0u);
        call_game(kClearSlots, load<uint32_t>(kSlotsPointer));
    }
    // The original jumps to the finishing routine after popping its frame.
    tail_call_game(kFinish);
}

// match_event_log_init: starts the event log at (x, y, z): the first entry
// (match_event_init_entry), no current or previous entry pointer, +0x38A0/
// +0x38A4 = 1/0, the four counters at +0x38A8..+0x38B0 and +0x38C0 = 10,
// +0x38B4 = -2, +0x38B8 = 0, +0x38BC = -1, both queues empty (queue A's first
// entry 511) with their flags clear, then the samples restarted and all
// events reset; the two words at +0x3C88/+0x3C8C take the first word of the
// context's +0x38 table.
void event_log_init(ContextPointer context, uint32_t ringAddress, float x, float y, float z) {
    constexpr uint32_t kInitEntry = 0x0C072084;      // match_event_init_entry(ring, x, y, z)
    constexpr uint32_t kRestartSamples = 0x0C072ABC; // match_ring_restart_samples(context, ring)
    constexpr uint32_t kResetAll = 0x0C073450;       // match_ring_reset_all(ring)
    constexpr uint32_t kAEntries = 0x3908, kBEntries = 0x3930, kQueueBytes = 32;
    constexpr uint32_t kAHead = 0x392C, kALast = 0x3928, kBHead = 0x3954, kBLast = 0x3950;
    constexpr uint32_t kFirstAEntry = 511;
    constexpr int32_t kCounterStart = 10;
    constexpr uint32_t kTable = 0x38;
    const EventRing ring(ringAddress);
    // Saved r13 and pr.
    GuestFrame frame(8);
    call_game(kInitEntry, ringAddress, x, y, z);
    store<uint32_t>(ring.previous_pointer_address(), 0);
    store<uint32_t>(ring.current_pointer_address(), 0);
    store<uint32_t>(ringAddress + 0x38A0, 1);
    store<uint32_t>(ringAddress + 0x38A4, 0);
    store<int32_t>(ringAddress + 0x38B0, kCounterStart);
    store<int32_t>(ringAddress + 0x38C0, kCounterStart);
    store<int32_t>(ringAddress + 0x38AC, kCounterStart);
    store<int32_t>(ringAddress + 0x38A8, kCounterStart);
    store<int32_t>(ringAddress + 0x38B4, -2);
    store<uint32_t>(ringAddress + 0x38B8, 0);
    store<int32_t>(ringAddress + 0x38BC, -1);
    for (uint32_t offset = 0; offset <= kQueueBytes - 4; offset += 4) {
        store<uint32_t>(ringAddress + kAEntries + offset, 0);
        store<uint32_t>(ringAddress + kBEntries + offset, 0);
    }
    store<uint32_t>(ringAddress + kAHead, 0);
    store<uint32_t>(ringAddress + kALast, 0);
    store<uint32_t>(ringAddress + kAEntries, kFirstAEntry);
    store<uint32_t>(ringAddress + kBHead, 0);
    store<uint32_t>(ringAddress + kBLast, 0);
    store<uint8_t>(ringAddress + 0x3959, 0);
    store<uint8_t>(ring.first_high_flag_address(), 0);
    store<uint8_t>(ringAddress + 0x3C91, 0);
    call_game(kRestartSamples, context, ringAddress);
    call_game(kResetAll, ringAddress);
    const uint32_t first = load<uint32_t>(load<uint32_t>(context.address + kTable));
    store<uint32_t>(ringAddress + 0x3C8C, first);
    store<uint32_t>(ringAddress + 0x3C88, first);
}

// match_ring_mark_drops: between the sample queue B leads to and the one
// queue A leads to, finds for each of the 21 height thresholds at 0C1927AC
// (three groups of seven, each decreasing) the first sample lower than it, and
// stores its position and sequence in the matching 16-byte timer record from
// +0x3B24 (x, y, z, then the sequence at +12). While the world ring's current
// entry has a negative value at +0x18 the search starts at the counter
// instead of queue B's entry (whose height is then taken from that entry).
void mark_drops(ContextPointer context, uint32_t ringAddress) {
    constexpr uint32_t kQueueAPeek = 0x0C0719CE;    // match_queue_a_peek(ring, offset)
    constexpr uint32_t kQueueBPeek = 0x0C071B44;    // match_queue_b_peek(ring, offset, out height)
    constexpr uint32_t kEventGetXYZ = 0x0C070F50;   // match_event_get_xyz(ring, sequence, x, y, [stack] z)
    constexpr uint32_t kWorldRing = 0x04, kEntryValue = 0x18, kEntryHeight = 0x0C;
    constexpr uint32_t kThresholds = 0x0C1927AC;    // floats, 7 per group
    constexpr uint32_t kRecords = 0x3B24, kRecordSize = 16, kRecordSequence = 12;
    constexpr uint32_t kGroups = 3, kPerGroup = 7;
    constexpr uint32_t kLocalHeight = 12;
    const EventRing ring(ringAddress);
    const SavedMacl savedMacl;
    // Six saved registers, pr, MACL and 16 bytes of locals.
    GuestFrame frame(48);

    const int32_t last = call_game<int32_t>(kQueueAPeek, ringAddress, 0u);
    constexpr uint32_t kCurrentPointer = 0x3898;   // EventRing::current_pointer_address
    const auto world_current = [&] {
        return load<uint32_t>(load<uint32_t>(context.address + kWorldRing) + kCurrentPointer);
    };
    int32_t first;
    if (0.0f > load<float>(world_current() + kEntryValue)) {
        first = ring.sequence();
        store<float>(frame[kLocalHeight], load<float>(world_current() + kEntryHeight));
    } else {
        first = call_game<int32_t>(kQueueBPeek, ringAddress, 0u, frame[kLocalHeight]);
    }
    if (first < 0 || last < 0 || first > last) return;

    uint32_t record = ringAddress + kRecords;
    for (uint32_t group = 0; group < kGroups; ++group) {
        const uint32_t thresholds = kThresholds + group * (4 * kPerGroup);
        for (uint32_t k = 0; k < kPerGroup; ++k, record += kRecordSize) {
            int32_t sequence = first;
            bool found = false;
            for (; sequence <= last; sequence = wrap_add(sequence, 1)) {
                const float threshold = load<float>(thresholds + 4 * k);
                const float height = load<float>(ring.slot(static_cast<uint32_t>(sequence)).address() + kEntryHeight);
                if (threshold > height) {
                    found = true;
                    break;
                }
            }
            if (!found) continue;
            GuestFrame pushed(4);   // the fifth argument
            store<uint32_t>(pushed[0], record + 8);
            call_game(kEventGetXYZ, ringAddress, static_cast<uint32_t>(sequence), record, record + 4);
            store<int32_t>(record + kRecordSequence, sequence);
        }
    }
}

// match_ring_advance: points `previous` at the last entry written and
// `current` at the next one, then counts it.
void ring_advance(uint32_t ringAddress) {
    const EventRing ring(ringAddress);
    const uint32_t sequence = static_cast<uint32_t>(ring.sequence());
    store<uint32_t>(ring.previous_pointer_address(), ring.slot(sequence - 1).address());
    store<uint32_t>(ring.current_pointer_address(), ring.slot(sequence).address());
    store<uint32_t>(ring.sequence_address(), sequence + 1);
}

// Writes the position of the current entry. The pointer is re-read for each
// component, as the original does.
void set_current_position(uint32_t ringAddress, float x, float y, float z) {
    const EventRing ring(ringAddress);
    store<float>(ring.current().x_address(), x);
    store<float>(ring.current().y_address(), y);
    store<float>(ring.current().z_address(), z);
}

// Writes the three 16-bit values (time first) of the current entry.
void set_current_words(uint32_t ringAddress, uint32_t word0, uint32_t word1, uint32_t word2) {
    const EventRing ring(ringAddress);
    store<uint16_t>(ring.current().word_address(0), static_cast<uint16_t>(word0));
    store<uint16_t>(ring.current().word_address(1), static_cast<uint16_t>(word1));
    store<uint16_t>(ring.current().word_address(2), static_cast<uint16_t>(word2));
}

// Time from the previous entry to the current one (0 while the word at +0x18
// is clear).
int32_t time_since_previous(uint32_t ringAddress) {
    const EventRing ring(ringAddress);
    if (ring.delta_enable() == 0) return 0;
    const int32_t previousTime = load<int16_t>(ring.previous().time_address());
    const int32_t currentTime = load<int16_t>(ring.current().time_address());
    return wrap_sub(currentTime, previousTime);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C070F2E, match_event_get_xz, game::match::event_get_xz)
VS2_GAME_FUNCTION(0x0C070F50, match_event_get_xyz, game::match::event_get_xyz)
VS2_GAME_FUNCTION(0x0C071D50, match_track_sample_at, game::match::track_sample_at)
VS2_GAME_FUNCTION(0x0C07122A, match_queue_a_head_value1, game::match::queue_a_head_value1)
VS2_GAME_FUNCTION(0x0C07124C, match_queue_a_head_value2, game::match::queue_a_head_value2)
VS2_GAME_FUNCTION(0x0C0719CE, match_queue_a_peek, game::match::queue_a_peek)
VS2_GAME_FUNCTION(0x0C071B44, match_queue_b_peek, game::match::queue_b_peek)
VS2_GAME_FUNCTION(0x0C071C10, match_queue_b_lead, game::match::queue_b_lead)
VS2_GAME_FUNCTION(0x0C071A14, match_queue_a_lead, game::match::queue_a_lead)
VS2_GAME_FUNCTION(0x0C071A70, match_queue_a_find, game::match::queue_a_find)
VS2_GAME_FUNCTION(0x0C07280C, match_ring_record_sample, game::match::record_sample)
VS2_GAME_FUNCTION(0x0C07290C, match_ring_pick_target, game::match::pick_target)
VS2_GAME_FUNCTION(0x0C072AF2, match_ring_step, game::match::ring_step)
VS2_GAME_FUNCTION(0x0C071308, match_ring_frame, game::match::ring_frame)
VS2_GAME_FUNCTION(0x0C072FAE, match_ring_handle_events, game::match::handle_events)
VS2_GAME_FUNCTION(0x0C071EB4, match_ring_mark_drops, game::match::mark_drops)
VS2_GAME_FUNCTION(0x0C07196A, match_queue_a_push, game::match::queue_a_push)
VS2_GAME_FUNCTION(0x0C072C90, match_ring_mark_track, game::match::mark_track)
VS2_GAME_FUNCTION(0x0C073494, match_ring_reset_events, game::match::reset_events)
VS2_GAME_FUNCTION(0x0C07126E, match_ring_set_owner, game::match::set_owner)
VS2_GAME_FUNCTION(0x0C0711A0, match_event_clear, game::match::event_clear)
VS2_GAME_FUNCTION(0x0C072ABC, match_ring_restart_samples, game::match::restart_samples)
VS2_GAME_FUNCTION(0x0C073450, match_ring_reset_all, game::match::reset_all_events)
VS2_GAME_FUNCTION(0x0C07317A, match_start_event_side, game::match::start_side)
VS2_GAME_FUNCTION(0x0C072BDC, match_queue_reset, game::match::queue_reset)
VS2_GAME_FUNCTION(0x0C070E30, match_begin_event_track, game::match::begin_track)
VS2_GAME_FUNCTION(0x0C071E7C, match_decay_timers, game::match::decay_timers)
VS2_GAME_FUNCTION(0x0C071E9C, match_clear_timers, game::match::clear_timers)
VS2_GAME_FUNCTION(0x0C071FAC, match_ring_advance, game::match::ring_advance)
VS2_GAME_FUNCTION(0x0C071FE2, match_event_set_position, game::match::set_current_position)
VS2_GAME_FUNCTION(0x0C071FFC, match_event_set_words, game::match::set_current_words)
VS2_GAME_FUNCTION(0x0C072012, match_event_time_delta, game::match::time_since_previous)
VS2_GAME_FUNCTION(0x0C070B7C, match_event_log_init, game::match::event_log_init)
VS2_GAME_FUNCTION(0x0C072A3C, match_queue_extend, game::match::queue_extend)
VS2_GAME_FUNCTION(0x0C070FA8, match_ring_launch, game::match::launch)
