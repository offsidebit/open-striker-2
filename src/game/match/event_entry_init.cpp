// Initializing an event entry.
#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::match {

// match_event_init_entry(entry, x, y, z): the entry starts active (byte +0 and words +4, +8 set to 1, the word +20
// to 15, the counters +12, +16, +24, +56, +60, +64, +76 and the byte +28 cleared), both of its points (+32 and +44)
// at (x, y, z), its floats +68, +72, +80 and +84 at 0, and its matrix (+88, 16 floats) the identity - built in
// XMTRX, which keeps it.
void init_event_entry(uint32_t entry, float x, float y, float z) {
    store<uint8_t>(entry, 1);
    store<uint32_t>(entry + 8, 1);
    store<uint32_t>(entry + 4, 1);
    store<uint32_t>(entry + 12, 0);
    store<uint32_t>(entry + 16, 0);
    store<uint32_t>(entry + 20, 15);
    store<uint8_t>(entry + 28, 0);
    store<uint32_t>(entry + 24, 0);
    store<float>(entry + 44, x);
    store<float>(entry + 32, x);
    store<float>(entry + 48, y);
    store<float>(entry + 36, y);
    store<float>(entry + 52, z);
    store<float>(entry + 40, z);
    store<uint32_t>(entry + 64, 0);
    store<uint32_t>(entry + 60, 0);
    store<uint32_t>(entry + 56, 0);
    store<float>(entry + 68, 0.0f);
    store<float>(entry + 72, 0.0f);

    math::require_single_moves("match init_event_entry with FPSCR.SZ=1");
    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    for (int i = 15; i >= 0; --i) store<float>(entry + 88 + 4 * i, m[i]);

    store<uint32_t>(entry + 76, 0);
    store<float>(entry + 84, 0.0f);
    store<float>(entry + 80, 0.0f);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C072084, match_event_init_entry, game::match::init_event_entry)
