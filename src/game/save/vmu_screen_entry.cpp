// Entry of the memory card screen: its first frame prepares the sprites and assets, later frames run the
// screen's update.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kScreenUpdate = 0x0C11EEEC;          // (mode + 8) -> screen result
constexpr uint32_t kSpriteLayerClearFlagsAll = 0x0C122CC0;
constexpr uint32_t kAssetGroupReleaseAll = 0x0C0EC45C;  // (group)
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;       // (entry)

constexpr uint32_t kFrameCounter = 0x0C349F38;          // word: frames since the screen opened
constexpr uint32_t kPanelSide = 0x0C349F2A;             // signed byte: which of the two layout records to use
constexpr uint32_t kChoice = 0x0C349F1F;                // byte: the choice made on the screen; 0 while none
constexpr uint32_t kTimerByte = 0x0C349F1E;             // byte set to 20 when the screen opens
constexpr uint32_t kSettings = 0x0C2DB4B4;              // saved configuration; its first byte selects the panel side
constexpr uint32_t kSideAssets = 0x0C1A191C;            // byte per side: the asset entry the screen needs

constexpr uint32_t kReleasedAssetGroup = 43;
constexpr uint8_t kTimerStart = 20;
constexpr uint8_t kChoiceOpened = 1;
constexpr uint32_t kUpdateModeBias = 8;                 // the update takes the caller's mode plus 8

}  // namespace

// One frame of the memory card screen with `mode` (a signed byte). On the frame the counter is still 0 the
// screen is opened: sprite layer flags are cleared, the asset group 43 is released, the first byte of the saved
// configuration becomes the panel side, its asset entry is updated and the counter moves on; the result is 0. On
// every other frame the result is that of the screen update (0C11EEEC) for mode + 8.
uint32_t vmu_screen_frame(uint32_t mode) {
    GuestFrame frame(16);
    store<uint8_t>(frame[0], static_cast<uint8_t>(mode));
    if (load<uint32_t>(kFrameCounter) != 0) {
        return call_game<uint32_t>(kScreenUpdate, static_cast<uint32_t>(load<int8_t>(frame[0])) + kUpdateModeBias);
    }
    call_game<void>(kSpriteLayerClearFlagsAll);
    call_game<void>(kAssetGroupReleaseAll, kReleasedAssetGroup);
    store<uint8_t>(kPanelSide, static_cast<uint8_t>(load<int8_t>(kSettings)));
    const uint8_t side = static_cast<uint8_t>(load<int8_t>(kPanelSide));
    call_game<void>(kAssetSlotUpdate, static_cast<uint32_t>(load<uint8_t>(kSideAssets + side)));
    store<uint8_t>(kTimerByte, kTimerStart);
    store<uint8_t>(kChoice, kChoiceOpened);
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C120350, vmu_screen_frame, game::save::vmu_screen_frame)
