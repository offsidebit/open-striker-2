// Initialisation of the engine's work record (0x0C2D8198) at start-up.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kWorkRecord = 0x0C2D8198;
constexpr uint32_t kHeapCursor = 0x0C1A2788;       // word: rounded up to the next 2 KiB boundary
constexpr uint32_t kHeapAlignment = 2048;

// Words cleared in this order: the one at +212 first, then the two runs +128..+140 and +188..+204, the run
// +144..+180 and finally +256..+272.
constexpr uint32_t kClearedFirst = 212;
constexpr uint32_t kCopiedWord = 208;              // takes the word at 0x0C1A27D4
constexpr uint32_t kCopiedWordSource = 0x0C1A27D4;

struct HalfwordCopy {
    uint32_t offset;   // within the work record
    uint32_t source;   // address of the halfword copied there
};

// Halfwords copied from the settings area, in the order the original stores them.
constexpr HalfwordCopy kHalfwordCopies[] = {
    {216, 0x0C1A27E4}, {218, 0x0C1A27E6}, {220, 0x0C1A27EA}, {222, 0x0C1A27E8}, {224, 0x0C1A27EC},
    {226, 0x0C1A27EE}, {228, 0x0C1A27FC}, {230, 0x0C1A27FA}, {232, 0x0C1A27F0}, {234, 0x0C1A27F2},
    {236, 0x0C1A27F4}, {238, 0x0C1A27F6}, {240, 0x0C1A27F8}, {242, 0x0C1A27FE}, {244, 0x0C1A2800},
    {246, 0x0C1A2802},
};

void clear_words(uint32_t first_offset, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) store<uint32_t>(kWorkRecord + first_offset + 4 * i, 0);
}

}  // namespace

// Rounds the heap cursor up to a 2 KiB boundary, clears the work record's counters and copies the settings
// halfwords into it.
void init_work_globals() {
    store<uint32_t>(kHeapCursor, (load<uint32_t>(kHeapCursor) + kHeapAlignment - 1) & ~(kHeapAlignment - 1));
    store<uint32_t>(kWorkRecord + kClearedFirst, 0);
    clear_words(128, 4);    // +128 .. +140
    clear_words(188, 5);    // +188 .. +204
    clear_words(144, 10);   // +144 .. +180
    store<uint32_t>(kWorkRecord + kCopiedWord, load<uint32_t>(kCopiedWordSource));
    for (const HalfwordCopy& copy : kHalfwordCopies) {
        store<uint16_t>(kWorkRecord + copy.offset, load<uint16_t>(copy.source));
    }
    clear_words(256, 5);    // +256 .. +272
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D218, game_init_work_globals, game::engine::init_work_globals)
