// The default scene configuration of the tile accelerator.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {

// Builds the scene configuration block (63 words, passed by value on the stack) with the game's default values and
// hands it to pvr_set_video_timing (0C05A120), which packs it into the tile accelerator's registers. Word 28 of the
// block is 22 when the allocation mode at 0C23A65C is 6 and 31 otherwise; 0C23A97C is set to 480 and its two
// neighbours to 480 + 40 and 40 (the word at +12 of the block).
void ta_setup_default_scene() {
    constexpr uint32_t kConfigScene = 0x0C05A120;     // pvr_set_video_timing(block by value)
    constexpr uint32_t kAllocMode = 0x0C23A65C;
    constexpr int32_t kShortListMode = 6;
    constexpr uint32_t kBlockBytes = 252;
    constexpr uint32_t kSavedBytes = 8;               // saved register and pr above the block
    constexpr uint32_t kPrimaryOffset = 12;           // block word holding 40
    constexpr uint32_t kHeightA = 0x0C23A97C, kSumB = 0x0C23A974, kBase = 0x0C23A978;
    constexpr int32_t kScreenHeight = 480, kMargin = 40;
    constexpr uint32_t kModeWord = 112;

    GuestFrame locals(kBlockBytes + kSavedBytes);
    const auto put = [&](uint32_t offset, int32_t value) { store<int32_t>(locals[offset], value); };
    put(8, 857);
    put(20, 524);
    put(0, 126);
    put(4, 837);
    put(12, kMargin);
    put(16, 520);
    put(24, 63);
    put(28, 3);
    put(32, 793);
    put(36, 15);
    put(116, 520);
    put(120, 21);
    put(52, 0);
    put(56, 0);
    put(60, 0);
    put(64, 0);
    put(68, 0);
    put(kModeWord, load<int32_t>(kAllocMode) == kShortListMode ? 22 : 31);
    put(108, 0);
    put(40, 0);
    put(44, 0);
    put(48, 0);
    put(72, 1);
    put(76, 0);
    put(80, 0);
    put(84, 0);
    put(88, 0);
    put(92, 0);
    put(104, 0);
    put(96, 0);
    put(100, kScreenHeight);
    constexpr int32_t kTailWord = 144;   // a value that also locates the block's last words (+240..+248)
    put(kTailWord + 104, kTailWord);        // +248, overwritten below
    put(kTailWord + 96, 35);                // +240
    put(kTailWord + 100, 35);               // +244
    put(kTailWord + 104, kTailWord + 24);   // +248
    put(kTailWord + 96, kMargin);           // +240
    put(kTailWord + 100, kMargin);          // +244
    store<int32_t>(kHeightA, kScreenHeight);
    store<int32_t>(kSumB, load<int32_t>(locals[kPrimaryOffset]) + load<int32_t>(kHeightA));
    store<int32_t>(kBase, load<int32_t>(locals[kPrimaryOffset]));
    {
        GuestFrame arguments(kBlockBytes);
        copy_words_unrolled(arguments[0], locals[0], kBlockBytes);
        call_game(kConfigScene);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C05AA20, ta_setup_default_scene, game::gfx::ta_setup_default_scene)
