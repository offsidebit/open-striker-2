// A distance-based weight for an AI target choice.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kZoneLimitReached = 0x0C06811C;  // ai_zone_limit_reached(player, &excess) -> 0 when not reached
constexpr uint32_t kActionWeight = 0x0C0E25F4;      // ai_action_weight(ai, slot entry) -> float

constexpr uint32_t kPlayerSlotIndex = 68;           // s16: index into the context's slot table (+56)
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kContextSlotTable = 56;
constexpr uint32_t kSlotKind = 17;                  // u8
constexpr uint8_t kKindZone = 23;

constexpr int32_t kBaseWeight = 15, kFarBonus = 10;
constexpr float kFarDistance = 0x1.4cccccp+0f;      // game value 1.29999995 (0x3FA66666)
constexpr float kFarStep = 0x1.0ac082p+1f;          // game value 2.08399987 (0x40056041)
constexpr int32_t kWeightPerStep = 16;

}  // namespace

// ai_action_weight_adjust @0C0E5058: 15, plus 10 + 16 per 2.084 of `distance` beyond 1.3; or, for a zone slot
// whose limit is not reached, plus trunc(excess / ai_action_weight). The far case leaves distance / 2.084 in the
// distance register, as the original does: ai_action_weight reads that register on some paths.
int32_t action_weight_adjust(uint32_t player, float distance, ContextPointer context) {
    GuestFrame frame(20);   // three registers, pr and the excess written by ai_zone_limit_reached at frame[0]
    const int32_t index = load<int16_t>(player + kPlayerSlotIndex);
    const uint32_t slot = load<uint32_t>(load<uint32_t>(context.address + kContextSlotTable) + 4 * index);
    if (distance > kFarDistance) {
        const float steps = distance / kFarStep;
        g_cpu.fr.f[4] = steps;
        return kBaseWeight + static_cast<int32_t>(op_ftrc(steps)) * kWeightPerStep + kFarBonus;
    }
    int32_t weight = kBaseWeight;
    if (load<uint8_t>(slot + kSlotKind) == kKindZone && call_game<uint32_t>(kZoneLimitReached, player, frame[0]) == 0) {
        const float actionWeight = call_game<float>(kActionWeight, load<uint32_t>(player + kPlayerAi), slot);
        weight += static_cast<int32_t>(op_ftrc(load<float>(frame[0]) / actionWeight));
    }
    return weight;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E5058, ai_action_weight_adjust, game::player::action_weight_adjust)
