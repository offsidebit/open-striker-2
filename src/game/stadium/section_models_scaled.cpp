// The models of a stand group drawn at 0.7 (model_draw_index_saved_mtx_lerp), for the sections in view.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::stadium {

// hud_draw_slot_banner: `group` points at the group's number (u8). The group has the s8 count at 0C17AAD8[number]
// of 4-byte entries listed by the word at 0C19A26C + 4 * number (s16 model at +0, s8 section at +2). Every entry
// whose section is in view (its word at 0C2E4508 is 1) and whose position's parity matches bit 0 of the match
// state's word at +44 is drawn with 0.7.
void draw_group_models_scaled(uint32_t group, ContextPointer context) {
    constexpr uint32_t kGroupCounts = 0x0C17AAD8;     // s8 per group
    constexpr uint32_t kGroupEntries = 0x0C19A26C;    // word per group: entry list
    constexpr uint32_t kSectionFlags = 0x0C2E4508;    // u32 per section: 1 in view
    constexpr uint32_t kDrawModelLerp = 0x0C11462C;   // model_draw_index_saved_mtx_lerp(model, t)
    constexpr int32_t kInView = 1;
    constexpr float kScale = 0x1.666666p-1f;          // 0.7 (0x3F333333)
    GuestFrame frame(32);   // saved r8..r13, fr15 and pr
    const uint32_t parity = load<uint32_t>(load<uint32_t>(context.address + 52) + 44) & 1;
    const uint32_t number = load<uint8_t>(group);
    const int32_t count = load<int8_t>(kGroupCounts + number);
    uint32_t entry = load<uint32_t>(kGroupEntries + 4 * number);
    if (count <= 0) return;
    for (int32_t i = 0;;) {
        const uint32_t section = signed_index(load<int8_t>(entry + 2));
        if (load<int32_t>(kSectionFlags + 4 * section) == kInView && parity == (static_cast<uint32_t>(i) & 1))
            call_game(kDrawModelLerp, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(entry))), kScale);
        ++i;
        entry += 4;
        if (i >= count) break;
        loop_back_edge(0x0C0FD096);
    }
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FD060, hud_draw_slot_banner, game::stadium::draw_group_models_scaled)
