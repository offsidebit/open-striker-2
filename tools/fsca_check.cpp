// Compares vs2::fsca with the sine and cosine it stands for, for all 65536 angles:
//   g++ -std=c++17 -O2 -ffp-contract=off -Isrc/cpu -Isrc/port tools/fsca_check.cpp -o work/fsca_check && work/fsca_check
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "sh4ctx.h"

namespace {

constexpr double kTurn = 2.0 * 3.14159265358979323846;

// The hardware's zeros and their signs at the quarter turns, double precision elsewhere.
float sine(uint32_t angle) { return angle == 0x8000 ? -0.0f : static_cast<float>(std::sin(angle * (kTurn / 65536.0))); }
float cosine(uint32_t angle) {
    if (angle == 0x4000) return -0.0f;
    if (angle == 0xC000) return 0.0f;
    return static_cast<float>(std::cos(angle * (kTurn / 65536.0)));
}
bool same(float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0; }

}  // namespace

int main() {
    int different = 0;
    for (uint32_t angle = 0; angle < 65536; ++angle) {
        const vs2::FscaResult r = vs2::fsca(angle | 0xABCD0000u);   // only the low half counts
        if (same(r.sine, sine(angle)) && same(r.cosine, cosine(angle))) continue;
        if (++different <= 8)
            std::printf("%04X: %a %a, expected %a %a\n", angle, r.sine, r.cosine, sine(angle), cosine(angle));
    }
    std::printf("%d of 65536 angles differ\n", different);
    return different != 0;
}
