// The probe helper of ai_state_probe_advance.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/ball/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::player {
namespace {

constexpr float kHalf = 0.5f;

}  // namespace

// For the pair of probe objects `first` (id +68 = 628) and `second` (id 629): their weights +1192 become 1, or - with
// the first one's float +1184 between 30 and 120 - (120 - (own +1184 - mean of both)) / 120.
void state_probe_helper(uint32_t first, uint32_t second) {
    constexpr uint32_t kProbeId = 68, kProbeValue = 1184, kProbeWeight = 1192;
    constexpr int32_t kFirstId = 628, kSecondId = 629;
    constexpr float kLow = 30.0f, kHigh = 120.0f;
    if (load<int16_t>(first + kProbeId) != kFirstId || load<int16_t>(second + kProbeId) != kSecondId) return;
    const float a = load<float>(first + kProbeValue);
    const float b = load<float>(second + kProbeValue);
    const float mean = (a + b) * kHalf;
    float firstWeight = 1.0f, secondWeight = 1.0f;
    if (a > kLow && kHigh > a) {
        secondWeight = (kHigh - (b - mean)) / kHigh;
        firstWeight = (kHigh - (a - mean)) / kHigh;
    }
    store<float>(first + kProbeWeight, firstWeight);
    store<float>(second + kProbeWeight, secondWeight);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BC33C, ai_state_probe_helper, game::player::state_probe_helper)
