// Leaving the save screens: both routines clear the sprite layers and give back the screens' asset groups, then
// load what comes next - the screen side's own group again, or the match information panel's assets.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kClearLayerFlags = 0x0C122CC0;   // sprite_layer_clear_flags_all()
constexpr uint32_t kReleaseGroup = 0x0C0EC45C;      // asset_group_release_all(group)
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;   // asset_slot_update(group)
constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E; // hud_place_scaled_panels()
constexpr uint32_t kDrawMatchInfo = 0x0C0E928C;     // hud_draw_match_info()

constexpr uint32_t kPanelSide = 0x0C349F2A;      // byte: which of the two layout records the screen uses
constexpr uint32_t kSavedPanelSide = 0x0C2DB4B4; // byte: the side kept in the saved configuration
constexpr uint32_t kSideAssets = 0x0C1A191C;     // byte per side: the asset group of the screen
constexpr uint32_t kGroupTable = 0x0C165254;     // u32 per index: an asset group
constexpr uint32_t kGroupIndex = 0x0C2DCEB8;     // u32: index into kGroupTable
constexpr uint32_t kSaveScreenGroup = 10;

uint32_t side_asset_group() { return load<uint8_t>(kSideAssets + load<uint8_t>(kPanelSide)); }
uint32_t indexed_group() { return load<uint32_t>(kGroupTable + (load<uint32_t>(kGroupIndex) << 2)); }

}  // namespace

// Releases the save screen's group and the indexed group, takes the panel side back from the saved configuration
// and continues into asset_slot_update for that side's group (a tail call).
void save_release_assets_and_sprites() {
    {
        GuestFrame frame(4);   // pr
        call_game(kClearLayerFlags);
        call_game(kReleaseGroup, kSaveScreenGroup);
        call_game(kReleaseGroup, indexed_group());
        store<uint8_t>(kPanelSide, load<uint8_t>(kSavedPanelSide));
    }
    tail_call_game(kAssetSlotUpdate, side_asset_group());
}

// Releases the side's group, loads the save screen's group and the indexed group, places the scaled panels and
// continues into hud_draw_match_info (a tail call).
void save_release_assets_and_panels() {
    {
        GuestFrame frame(4);   // pr
        call_game(kClearLayerFlags);
        call_game(kReleaseGroup, side_asset_group());
        call_game(kAssetSlotUpdate, kSaveScreenGroup);
        call_game(kAssetSlotUpdate, indexed_group());
        call_game(kPlaceScaledPanels);
    }
    tail_call_game(kDrawMatchInfo);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1203B0, save_release_assets_and_sprites, game::save::save_release_assets_and_sprites)
VS2_GAME_FUNCTION(0x0C1203E4, save_release_assets_and_panels, game::save::save_release_assets_and_panels)
