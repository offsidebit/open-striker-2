// Two byte queues (A and B), each a 512-byte buffer followed by read index, write index and count words,
// and the helpers that append fixed byte patterns to one or both of them. What consumes the bytes is not
// established; the patterns are named after their values.
#include <cstdint>
#include <initializer_list>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

struct ByteQueue {
    uint32_t buffer;
    uint32_t read() const { return buffer + kCapacity; }        // word
    uint32_t write() const { return buffer + kCapacity + 4; }   // word: next position to fill
    uint32_t count() const { return buffer + kCapacity + 8; }   // word: bytes queued
    static constexpr int32_t kCapacity = 512;
};
constexpr ByteQueue kQueueA{0x0C3028B4};
constexpr ByteQueue kQueueB{0x0C302AC0};

// Queue selectors: 0 = A, 1 = B, 2 = both.
constexpr uint32_t kSelectA = 0, kSelectB = 1, kSelectBoth = 2;

constexpr uint32_t kPushBytes = 0x0C076600;
constexpr uint32_t kPatternA = 0x0C0766C0;
constexpr uint32_t kPatternB = 0x0C07674A;

// Appends `count` copies of `value`, dropping bytes while the queue is full and wrapping the write index.
void push(const ByteQueue& queue, int32_t count, uint32_t value) {
    for (int32_t i = 0; i < count; ++i) {
        if (load<int32_t>(queue.count()) >= ByteQueue::kCapacity) continue;
        store<uint32_t>(queue.count(), load<uint32_t>(queue.count()) + 1);
        const uint32_t position = load<uint32_t>(queue.write()) + 1;
        store<uint32_t>(queue.write(), position);
        store<uint8_t>(queue.buffer + position - 1, static_cast<uint8_t>(value));
        if (load<int32_t>(queue.write()) >= ByteQueue::kCapacity) store<uint32_t>(queue.write(), 0);
    }
}

void push_one(uint32_t select, uint32_t value) { call_game<void>(kPushBytes, select, 1u, value); }

// The pattern helpers keep two registers, the return address and the selector (a local) on the stack.
constexpr uint32_t kPatternFrameBytes = 16;

// `count` times: for queue A the bytes `a`, for B the bytes `b`, for both A's then B's.
void push_pattern(uint32_t select, int32_t count, std::initializer_list<uint32_t> a,
                  std::initializer_list<uint32_t> b) {
    GuestFrame frame(kPatternFrameBytes);
    store<uint32_t>(frame[0], select);
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t which = load<uint32_t>(frame[0]);
        if (which != kSelectB)
            for (uint32_t value : a) push_one(kSelectA, value);
        if (which != kSelectA)
            for (uint32_t value : b) push_one(kSelectB, value);
    }
}

}  // namespace

// Appends `count` bytes of `value` to queue A (select 0), B (1) or both (2).
void queue_push_bytes(uint32_t select, int32_t count, uint32_t value) {
    if (select == kSelectA || select == kSelectBoth) push(kQueueA, count, value);
    if (select == kSelectB || select == kSelectBoth) push(kQueueB, count, value);
}

// Pattern 7, 3 for queue A and 5, 1 for queue B.
void queue_push_pattern_7351(uint32_t select, int32_t count) { push_pattern(select, count, {7, 3}, {5, 1}); }

// Pattern 22 for queue A and 6 for queue B.
void queue_push_pattern_22_6(uint32_t select, int32_t count) { push_pattern(select, count, {22}, {6}); }

// Pattern -10 for queue A and -26 for queue B.
void queue_push_pattern_f6_e6(uint32_t select, int32_t count) {
    push_pattern(select, count, {static_cast<uint32_t>(-10)}, {static_cast<uint32_t>(-26)});
}

// Empties both queues, then once queues both patterns above and a 14 to both queues (a branch into the
// shared helper at 0x0C076690 in the original, which keeps two registers and its return address).
void queues_reset() {
    for (const ByteQueue& queue : {kQueueA, kQueueB}) {
        store<uint32_t>(queue.read(), 0);
        store<uint32_t>(queue.write(), 0);
        store<uint32_t>(queue.count(), 0);
    }
    constexpr uint32_t kSavedBytes = 12;
    constexpr int32_t kRepeats = 1;
    GuestFrame frame(kSavedBytes);
    for (int32_t i = 0; i < kRepeats; ++i) {
        call_game<void>(kPatternA, kSelectBoth, 1u);
        call_game<void>(kPatternB, kSelectBoth, 1u);
        call_game<void>(kPushBytes, kSelectBoth, 1u, 14u);
    }
}

// `rounds` times: both patterns above and a 14, each to both queues (the helper queues_reset branches into).
void queue_push_rounds(int32_t rounds) {
    constexpr uint32_t kSavedBytes = 12;   // r12, r13 and the return address
    constexpr uint32_t kLoopHead = 0x0C07669E;
    GuestFrame frame(kSavedBytes);
    if (rounds <= 0) return;
    for (int32_t round = 1;; ++round) {
        call_game<void>(kPatternA, kSelectBoth, 1u);
        call_game<void>(kPatternB, kSelectBoth, 1u);
        call_game<void>(kPushBytes, kSelectBoth, 1u, 14u);
        if (round >= rounds) break;
        loop_back_edge(kLoopHead);
    }
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C0765CA, snd_queues_reset, game::sound::queues_reset)
VS2_GAME_FUNCTION(0x0C076600, snd_queue_push_bytes, game::sound::queue_push_bytes)
VS2_GAME_FUNCTION(0x0C0766C0, snd_queue_push_pattern_7351, game::sound::queue_push_pattern_7351)
VS2_GAME_FUNCTION(0x0C07674A, snd_queue_push_pattern_22_6, game::sound::queue_push_pattern_22_6)
VS2_GAME_FUNCTION(0x0C0767A0, snd_queue_push_pattern_f6_e6, game::sound::queue_push_pattern_f6_e6)
VS2_GAME_FUNCTION(0x0C076690, snd_queue_push_round_n, game::sound::queue_push_rounds)
