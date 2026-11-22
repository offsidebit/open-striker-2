// Default display parameters of a HUD record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kWordA = 144, kWordB = 148, kWordC = 152;  // words
constexpr uint32_t kFloatA = 156, kFloatB = 160, kFloatC = 164;  // floats
constexpr uint32_t kDefaultA = 7, kDefaultB = 4, kDefaultC = 5;
constexpr float kDefaultFloatA = 256.0f, kDefaultFloatB = 192.0f, kDefaultFloatC = 5120.0f;

}  // namespace

// hud_record_set_default_fields @0C0932C6. Its float stores are single moves: the audited callers (the formation
// placement 0C0C1CB8, 0C0C47AC and the replay camera 0C0D3480) run with FPSCR.SZ = 0 and switch no mode first;
// 0C0C5088, never audited, toggles SZ only in pairs before its call. The check stops the game if that is wrong.
void record_set_default_fields(uint32_t record) {
    gfx::vector_unit::require_single_moves("hud_record_set_default_fields");
    store<uint32_t>(record + kWordA, kDefaultA);
    store<uint32_t>(record + kWordB, kDefaultB);
    store<uint32_t>(record + kWordC, kDefaultC);
    store<float>(record + kFloatA, kDefaultFloatA);
    store<float>(record + kFloatB, kDefaultFloatB);
    store<float>(record + kFloatC, kDefaultFloatC);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0932C6, hud_record_set_default_fields, game::hud::record_set_default_fields)
