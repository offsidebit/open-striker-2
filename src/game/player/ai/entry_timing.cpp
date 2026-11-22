// Time and step estimates for the entry an object has in the lookup table, and the copy of the context point.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/ai/entry_refs.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntryLookupFunction = refs::kEntryLookup;

}  // namespace

// Time left (in the entry's u16 time units, as float) of the entry the lookup finds for the two arguments, relative to
// `now`; 1.0 if the range check of the first argument passes, 0.0 if the entry is not in the future.
float time_left(uint32_t object, uint32_t key, float now) {
    GuestFrame frame(12);  // saved fr15 and pr, one local
    if (call_game<int32_t>(kRangeFlagFunction, object, key, now) == 1) return 1.0f;
    const float stamp = static_cast<float>(load<uint16_t>(key + 4));
    if (now > stamp) return 0.0f;
    return stamp - now;
}

// Integer (truncated) result of (entry time - key's float at +0x4A0) / key's float at +0x4A8, where the entry is
// looked up from the two arguments and its time is the u16 at +4. 1 when the range check of `key` passes.
int32_t steps_until_entry(uint32_t object, uint32_t key) {
    GuestFrame frame(12);  // saved r13 and pr, one local
    if (call_game<int32_t>(kRangeFlagFunction, key, key) == 1) return 1;
    const uint32_t entry = call_game<uint32_t>(kEntryLookupFunction, object, key);
    const float time = static_cast<float>(load<uint16_t>(entry + 4));
    const float ratio = (time - load<float>(key + 1184)) / load<float>(key + 1192);
    return static_cast<int32_t>(op_ftrc(ratio));
}

// Copies the floats at +0x470 and +0x478 of the context's +0x128 record to out[0], out[1], after two lookups whose
// results are not used (the second is made with the entry's u16 time and may have side effects).
void store_context_pair(uint32_t out, uint32_t a, uint32_t b, ContextPointer context) {
    GuestFrame frame(20);  // saved r13 and pr, three locals
    constexpr uint32_t kSideEffectFunction = 0x0C0DA91A;
    const uint32_t entry = call_game<uint32_t>(kEntryLookupFunction, a, b);
    const uint32_t record = load<uint32_t>(context.address + 296);  // read between the two calls, as the original
    call_game<void>(kSideEffectFunction, b, static_cast<float>(load<uint16_t>(entry + 4)));
    const float second = load<float>(record + 1144);
    const float first = load<float>(record + 1136);
    store<float>(out, first);
    store<float>(out + 4, second);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0682A0, ai_time_left_for_entry, game::player::time_left)
VS2_GAME_FUNCTION(0x0C0686AE, ai_steps_until_entry, game::player::steps_until_entry)
VS2_GAME_FUNCTION(0x0C068958, ai_copy_context_point, game::player::store_context_pair)
