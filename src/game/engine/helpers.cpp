// General-purpose helpers: linked lists, per-object random numbers, bounded
// stepping, memory fills, and the frame callback runner.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

// --- random numbers of a game object ---
// A node of a doubly linked list: +4 "previous", +8 "next".
class ListNode : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t previous() const { return load<uint32_t>(at(4)); }
    uint32_t next() const { return load<uint32_t>(at(8)); }
    void set_previous(uint32_t node) const { store<uint32_t>(at(4), node); }
    void set_next(uint32_t node) const { store<uint32_t>(at(8), node); }
};

// A record with two words at +8 and +12.
class WordPairRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_word_8(uint32_t value) const { store<uint32_t>(at(8), value); }
    void set_word_12(uint32_t value) const { store<uint32_t>(at(12), value); }
};

// Per-player state record (0x28 bytes) cleared by clear_state_record.
class PlayerStateRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_byte_0(uint8_t v) const { store<uint8_t>(at(0), v); }
    void set_byte_1(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_half_2(uint16_t v) const { store<uint16_t>(at(2), v); }
    void set_float_4(float v) const { store<float>(at(4), v); }
    void set_float_8(float v) const { store<float>(at(8), v); }
    void set_half_12(uint16_t v) const { store<uint16_t>(at(12), v); }
    void set_float_16(float v) const { store<float>(at(16), v); }
    void set_float_20(float v) const { store<float>(at(20), v); }
    void set_float_24(float v) const { store<float>(at(24), v); }
    void set_word_28(uint32_t v) const { store<uint32_t>(at(28), v); }
    void set_float_32(float v) const { store<float>(at(32), v); }
    void set_float_36(float v) const { store<float>(at(36), v); }
};
constexpr uint32_t kRandomMultiplier = 0x00AB0123;
constexpr float kRandomScale = 2147483648.0f;       // 2^31
constexpr uint32_t kGlobalRandomSeed = 0x0C2CB0E8;  // word: seed used by random_reseed
constexpr uint32_t kNameHashStart = 218;

// Next state of the generator: multiply-add, then the two halves swapped.
uint32_t advance_random_state(uint32_t state) {
    const uint32_t next = state * kRandomMultiplier + 1;
    return (next << 16) | (next >> 16);
}

// Lower-case ASCII letters to upper case; other values are unchanged. The
// argument is a sign-extended byte (as the original passes it).
int32_t upper_case_byte(int32_t c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

// --- frame callbacks ---
constexpr uint32_t kCallbackHeads = 0x0C1AA948;        // 13 list heads (see system.cpp)
constexpr uint32_t kHardwareCounter = 0xFF100008;      // sampled before and after the callbacks
constexpr uint32_t kCounterBefore = 0x0C1AA938;
constexpr uint32_t kCounterAfter = 0x0C1AA93C;
constexpr uint32_t kFrameHook = 0x0C1AB680;            // word: optional function run after list 0

}  // namespace

// Runs every callback of list `index`: function at +0 called with the node's
// +8 word. The next pointer is read after the call, so a callback may unlink
// its own node's successor.
void callback_run_list(uint32_t index) {
    GuestFrame frame(8);  // saved r14 and pr
    uint32_t node = load<uint32_t>(kCallbackHeads + 4 * index);
    while (node != 0) {
        const CallbackNode callback(node);
        const uint32_t function = callback.function();
        const uint32_t argument = callback.argument();
        call_game<void>(function, argument, ContextPointer{node});
        node = callback.next();
    }
}

// Samples the hardware counter, runs callback list 0 and the optional frame
// hook, then samples the counter again. Returns 0.
int run_frame_callbacks_timed() {
    GuestFrame frame(8);  // saved r14 and pr
    store<uint32_t>(kCounterBefore, load<uint32_t>(kHardwareCounter));
    callback_run_list(0);
    const uint32_t hook = load<uint32_t>(kFrameHook);
    if (hook != 0) call_game<void>(hook, 0u, ContextPointer{hook});  // no arguments (r4 unspecified); the original has r14 = hook
    store<uint32_t>(kCounterAfter, load<uint32_t>(kHardwareCounter));
    return 0;
}

// Float in [0, 1]: |state / 2^31| of the object's next random state.
float random_float_abs(ContextPointer object) {
    const RandomStateBlock block(RandomObject(object.address).state_block());
    const uint32_t state = advance_random_state(block.state());
    block.set_state(state);
    const float value = static_cast<float>(static_cast<int32_t>(state));
    return std::fabs(value / kRandomScale);
}

// Next 32-bit random state of the object (also stored back).
uint32_t random_next_state(ContextPointer object) {
    const RandomStateBlock block(RandomObject(object.address).state_block());
    const uint32_t state = advance_random_state(block.state());
    block.set_state(state);
    return state;
}

// Moves `current` toward `target` by at most `limit` (compared on the signed
// 16-bit difference): returns `target` when it is closer than `limit`,
// otherwise current +/- limit in the direction of the target. All 32 bits of
// the result are significant.
uint32_t step_toward(uint32_t current, uint32_t target, int32_t limit) {
    const int32_t delta = static_cast<int16_t>(target - current);
    const int32_t distance = static_cast<int32_t>(static_cast<uint32_t>(delta >= 0 ? delta : -delta) & 0xFFFF);
    if (distance < limit) return target;
    return delta >= 0 ? current + static_cast<uint32_t>(limit) : current - static_cast<uint32_t>(limit);
}

// Same stepping, with the result truncated to 16 bits.
uint32_t step_toward_u16(uint32_t current, uint32_t target, int32_t limit) {
    return step_toward(current, target, limit) & 0xFFFF;
}

// Fills `byte_count` bytes from `destination` with the word `value` (whole
// words first, then the low byte of the value for the 0-3 leftover bytes).
// Returns the address just past the filled area.
uint32_t fill_words_then_bytes(uint32_t destination, uint32_t value, uint32_t byte_count) {
    for (uint32_t words = byte_count >> 2; words != 0; --words, destination += 4) {
        store<uint32_t>(destination, value);
    }
    for (uint32_t tail = byte_count & 3; tail != 0; --tail, ++destination) {
        store<uint8_t>(destination, static_cast<uint8_t>(value));
    }
    return destination;
}

// Copies three halfwords.
void copy_three_halfwords(uint32_t destination, uint32_t source) {
    for (uint32_t offset = 0; offset < 6; offset += 2) {
        store<uint16_t>(destination + offset, load<uint16_t>(source + offset));
    }
}

// Stores two words at +8 and +12.
void set_words_8_12(uint32_t record, uint32_t a, uint32_t b) {
    const WordPairRecord pair(record);
    pair.set_word_8(a);
    pair.set_word_12(b);
}

// 1 when b >= a (unsigned), else 0.
int not_greater_u32(uint32_t a, uint32_t b) { return a > b ? 0 : 1; }

// Seeds the object's generator: advances the global seed (same multiply-add
// and half swap, but only the object's state word is written back), then runs
// the object's generator max(1, seed & 3) more times.
void random_reseed(ContextPointer object) {
    const uint32_t state = advance_random_state(load<uint32_t>(kGlobalRandomSeed));
    RandomStateBlock(RandomObject(object.address).state_block()).set_state(state);
    int32_t rounds = static_cast<int32_t>(((state & 0x300) >> 12) | (state & 3));
    do {
        random_next_state(object);
        --rounds;
    } while (rounds > 0);
}

// 8-bit hash of a NUL-terminated string: (218 + sum of the upper-cased
// characters) / 4, truncated to a byte.
uint32_t name_hash(uint32_t text) {
    uint32_t sum = kNameHashStart;
    for (; load<int8_t>(text) != 0; ++text) {
        sum += static_cast<uint32_t>(upper_case_byte(load<int8_t>(text))) & 0xFF;
    }
    return (sum >> 2) & 0xFF;
}

// Case-insensitive comparison of two NUL-terminated strings: 1 when equal.
int equal_ignoring_case(uint32_t a, uint32_t b) {
    while (load<int8_t>(a) != 0) {
        const int8_t x = static_cast<int8_t>(upper_case_byte(load<int8_t>(a++)));
        const int8_t y = static_cast<int8_t>(upper_case_byte(load<int8_t>(b++)));
        if (x != y) return 0;
    }
    return load<int8_t>(b) == 0 ? 1 : 0;
}

// Clears a per-player state record (fields at +0..+36).
void clear_state_record(uint32_t record_address) {
    const PlayerStateRecord record(record_address);
    record.set_byte_1(0);
    record.set_byte_0(0);
    record.set_half_2(0);
    record.set_half_12(0);
    record.set_float_8(0.0f);
    record.set_float_4(0.0f);
    record.set_float_24(0.0f);
    record.set_float_20(0.0f);
    record.set_float_16(0.0f);
    record.set_word_28(0);
    record.set_float_36(0.0f);
    record.set_float_32(0.0f);
}

// Fills 384 words with 0 (flag low byte zero) or 0x0F0F0F0F.
void fill_384_words(uint32_t destination, uint32_t flag) {
    const uint32_t value = (flag & 0xFF) == 0 ? 0 : 0x0F0F0F0F;
    for (int i = 0; i < 384; ++i, destination += 4) store<uint32_t>(destination, value);
}

// Copies byte_count / 4 words, then for each leftover byte reads one more
// whole source word and stores its low byte (so the source can be read up to
// 12 bytes past byte_count). Returns the end of the destination.
uint32_t copy_words_then_low_bytes(uint32_t destination, uint32_t source, uint32_t byte_count) {
    for (uint32_t words = byte_count >> 2; words != 0; --words, source += 4, destination += 4) {
        store<uint32_t>(destination, load<uint32_t>(source));
    }
    for (uint32_t tail = byte_count & 3; tail != 0; --tail, source += 4, ++destination) {
        store<uint8_t>(destination, static_cast<uint8_t>(load<uint32_t>(source)));
    }
    return destination;
}

// --- doubly linked lists ---
// A node has two link words: +4 ("previous") and +8 ("next"); a list is a
// head word and a tail word that point at the first and last node.

// Unlinks `node`, fixing up the head/tail words when it was an end.
void list_remove(uint32_t head_word, uint32_t tail_word, uint32_t node_address) {
    const ListNode node(node_address);
    const uint32_t previous = node.previous();
    const uint32_t next = node.next();
    if (previous == 0) {
        store<uint32_t>(head_word, node.next());
    } else {
        ListNode(previous).set_next(node.next());
    }
    if (node.next() == 0) {
        store<uint32_t>(tail_word, node.previous());
    } else {
        ListNode(next).set_previous(node.previous());
    }
}

// Makes `node` the new first element.
void list_insert_front(uint32_t head_word, uint32_t tail_word, uint32_t node_address) {
    const ListNode node(node_address);
    const uint32_t first = load<uint32_t>(head_word);
    if (first == 0) {
        node.set_previous(0);
        node.set_next(0);
        store<uint32_t>(head_word, node_address);
        store<uint32_t>(tail_word, node_address);
    } else {
        node.set_previous(ListNode(first).previous());
        node.set_next(load<uint32_t>(head_word));
        ListNode(first).set_previous(node_address);
        store<uint32_t>(head_word, node_address);
    }
}

// Links `node` in after (or before, by the list's orientation) the existing
// node `anchor`; `head_word` is updated when anchor has no +8 link.
void list_insert_after(uint32_t head_word, uint32_t anchor_address, uint32_t node_address) {
    const ListNode anchor(anchor_address);
    const ListNode node(node_address);
    uint32_t other;
    if (node.next() == 0) {
        store<uint32_t>(head_word, anchor_address);
        anchor.set_previous(node_address);
        other = 0;
    } else {
        const uint32_t linked = node.next();
        ListNode(linked).set_previous(anchor_address);
        anchor.set_previous(node_address);
        other = node.next();
    }
    anchor.set_next(other);
    node.set_next(anchor_address);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C021FFA, util_cb_run_list, game::engine::callback_run_list)
VS2_GAME_FUNCTION(0x0C022140, sys_run_frame_callback_timed, game::engine::run_frame_callbacks_timed)
VS2_GAME_FUNCTION(0x0C10AA1C, rand_float_abs, game::engine::random_float_abs)
VS2_GAME_FUNCTION(0x0C10A9AA, rand_next16, game::engine::random_next_state)
VS2_GAME_FUNCTION(0x0C05ABAA, s16_step_toward, game::engine::step_toward)
VS2_GAME_FUNCTION(0x0C05AB7C, s16_step_toward_masked, game::engine::step_toward_u16)
VS2_GAME_FUNCTION(0x0C10CD8E, mem_fill_u32, game::engine::fill_words_then_bytes)
VS2_GAME_FUNCTION(0x0C09C752, util_copy_short3, game::engine::copy_three_halfwords)
VS2_GAME_FUNCTION(0x0C09C768, util_set_xy, game::engine::set_words_8_12)
VS2_GAME_FUNCTION(0x0C0793AE, util_ge_u32, game::engine::not_greater_u32)
VS2_GAME_FUNCTION(0x0C0565F2, util_list_remove_node, game::engine::list_remove)
VS2_GAME_FUNCTION(0x0C0565B2, util_list_insert_front, game::engine::list_insert_front)
VS2_GAME_FUNCTION(0x0C0565D6, util_list_insert_after, game::engine::list_insert_after)
VS2_GAME_FUNCTION(0x0C10A91C, rand_reseed_object, game::engine::random_reseed)
VS2_GAME_FUNCTION(0x0C030466, file_name_hash, game::engine::name_hash)
VS2_GAME_FUNCTION(0x0C030406, str_equal_bytes, game::engine::equal_ignoring_case)
VS2_GAME_FUNCTION(0x0C0BC418, util_clear_struct, game::engine::clear_state_record)
VS2_GAME_FUNCTION(0x0C10CA66, util_fill_words_384, game::engine::fill_384_words)
VS2_GAME_FUNCTION(0x0C10CDD0, mem_copy_words_then_low_bytes, game::engine::copy_words_then_low_bytes)
