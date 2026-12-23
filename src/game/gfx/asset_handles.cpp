// Releasing the asset handles a scene holds (block at 0C2D8198).
#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {

// Refreshes the textures, then releases (asset_release_entries) every non-zero handle of the scene block: the two pairs
// at +128/+136, the singles at +144..+160, +176, +180, +212, +196, +200 and - with the handle at +204 - the two
// handles 0C320334 and 0C320338 too; then runs engine_asset_requery_banks and continues into gfx_pack_control_word.
void asset_release_scene_handles() {
    constexpr uint32_t kScene = 0x0C2D8198;
    constexpr uint32_t kPairsA = 128, kPairsB = 136, kPairCount = 2;
    constexpr uint32_t kSingles[] = {144, 148, 152, 156, 160, 176, 180, 212, 196, 200};
    constexpr uint32_t kLinked = 204, kLinkedA = 0x0C320334, kLinkedB = 0x0C320338;
    const auto release_if_held = [](uint32_t slot) {
        if (load<uint32_t>(slot) != 0) call::asset_release_entries(load<uint32_t>(slot));
    };
    {
        GuestFrame frame(28);   // six saved registers and pr
        call::tex_refresh_all();
        for (uint32_t i = 0; i < kPairCount; ++i) {
            release_if_held(kScene + kPairsA + 4 * i);
            release_if_held(kScene + kPairsB + 4 * i);
        }
        for (uint32_t offset : kSingles) release_if_held(kScene + offset);
        if (load<uint32_t>(kScene + kLinked) != 0) {
            call::asset_release_entries(load<uint32_t>(kScene + kLinked));
            call::asset_release_entries(load<uint32_t>(kLinkedA));
            call::asset_release_entries(load<uint32_t>(kLinkedB));
        }
        call::engine_asset_requery_banks();
    }
    call::gfx_pack_control_word.tail();
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0A85F0, asset_release_scene_handles, game::gfx::asset_release_scene_handles)
