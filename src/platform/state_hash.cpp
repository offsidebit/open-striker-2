// VS2_STATE_HASH=N: every N-th rendered frame, a hash of all of guest main RAM ("[statehash] <render> <hash>"), so
// two runs that must not differ in game state (--gpu-transform on and off, docs/13-gpu-transform.md) can be
// compared frame by frame while their pictures legitimately differ.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dc.h"

namespace vs2 {
extern uint8_t* g_ram;

void state_hash_frame() {
    static const int every = [] {
        const char* v = std::getenv("VS2_STATE_HASH");
        return v ? std::max(1, std::atoi(v)) : 0;
    }();
    static uint64_t renders = 0;
    const uint64_t render = renders++;
    if (!every || render % every != 0 || !g_ram) return;
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t lane[4] = {1469598103934665603ull, 0x9E3779B97F4A7C15ull, 0xC2B2AE3D27D4EB4Full, 0x165667B19E3779F9ull};
    for (size_t i = 0; i < kRamSize; i += 32)
        for (int k = 0; k < 4; ++k) {
            uint64_t word;
            std::memcpy(&word, g_ram + i + k * 8, 8);
            lane[k] = (lane[k] ^ word) * kPrime;
        }
    std::fprintf(stderr, "[statehash] %llu %016llx\n", (unsigned long long)render,
                 (unsigned long long)(((lane[0] * kPrime ^ lane[1]) * kPrime ^ lane[2]) * kPrime ^ lane[3]));
}

}  // namespace vs2
