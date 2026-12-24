// Small helpers over the lists of records kept by the caller's "current object" (r14), and the emptying of the two
// player event lists.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// player_clear_listed_flags @0C085A70: clears the byte at +14 of each of the 22 records whose addresses are stored from +108 in
// the current object. Always leaves 0 as its result.
int32_t clear_listed_flags(ContextPointer context) {
    constexpr uint32_t kListOffset = 108;
    constexpr uint32_t kListBytes = 88;
    constexpr uint32_t kFlagOffset = 14;
    uint32_t offset = 0;
    do {
        const uint32_t record = load<uint32_t>(context.address + kListOffset + offset);
        offset += 4;
        store<uint8_t>(record + kFlagOffset, 0);
    } while (!(offset >= kListBytes));
    return 0;
}

// Ranks `count` values in descending order: ranks[i] is 0 for the largest value, equal values share a rank and ranks
// increase by one per distinct value. The search walks down from the maximum one unit at a time.
void rank_descending(const int32_t* values, int32_t* ranks, int32_t count) {
    if (count <= 0) return;
    int32_t level = values[0];
    for (int32_t i = 1; i < count; ++i) level = values[i] > level ? values[i] : level;
    for (int32_t ranked = 0, rank = 0; ranked < count; level = static_cast<int32_t>(static_cast<uint32_t>(level) - 1u)) {
        const int32_t before = ranked;
        for (int32_t i = 0; i < count; ++i) {
            if (values[i] != level) continue;
            ranks[i] = rank;
            ++ranked;
        }
        if (ranked != before) ++rank;
    }
}

// rank_words_descending @0C084988: the same over two arrays in game memory. Only the low byte of `count` is used, as
// a signed count.
void rank_words_descending(uint32_t values, uint32_t ranks, uint32_t count) {
    constexpr int32_t kMostValues = 127;
    const int32_t n = static_cast<int8_t>(count);
    int32_t valueWords[kMostValues], rankWords[kMostValues];
    for (int32_t i = 0; i < n; ++i) valueWords[i] = load<int32_t>(values + 4 * static_cast<uint32_t>(i));
    rank_descending(valueWords, rankWords, n);
    for (int32_t i = 0; i < n; ++i) store<int32_t>(ranks + 4 * static_cast<uint32_t>(i), rankWords[i]);
}

// Empties player event list B (its byte count).
void player_event_queue_clear() { store<uint8_t>(kEventListB, 0); }

// Empties player event list A (its byte count).
void player_event_queue2_clear() { store<uint8_t>(kEventListA, 0); }

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C085A70, player_clear_listed_flags, game::player::clear_listed_flags)
VS2_GAME_FUNCTION(0x0C084988, rank_words_descending, game::player::rank_words_descending)
VS2_GAME_FUNCTION(0x0C102962, player_event_queue_clear, game::player::player_event_queue_clear)
VS2_GAME_FUNCTION(0x0C104CB8, player_event_queue2_clear, game::player::player_event_queue2_clear)
