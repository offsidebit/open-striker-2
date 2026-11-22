// A dissolve on the VMU screen: a 48 x 32 picture (one byte per pixel, 15 lit, 0 dark) appears or disappears a few
// random pixels per step, on top of the picture the previous step left behind (kept at 0C285628).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::match {

// vmu_screen_dissolve(block, screen, step, disappearing): `block` selects the 1-bit picture bitmap_expand_rows
// expands. Step 0 draws nothing; from step 9 the picture is drawn whole. Otherwise the picture is expanded into a
// local buffer and the screen first gets every pixel lit in the remembered picture - except on the first step of an
// appearing dissolve (which forgets the remembered picture instead) and the eighth step of a disappearing one (which
// draws the whole picture). Then 350 random pixels where the picture is lit are lit (appearing) or darkened
// (disappearing), and the screen becomes the remembered picture.
void vmu_screen_dissolve(uint32_t block, uint32_t screen, uint32_t step, uint32_t disappearing) {
    constexpr uint32_t kSavedBytes = 28;               // r9..r13, fr15 and pr
    constexpr uint32_t kLocalBytes = 1548;
    constexpr uint32_t kLocalPicture = 12;             // the expanded picture, kPixels bytes
    constexpr uint32_t kSavedReturn = kLocalBytes;     // where the original keeps pr, just past the picture
    constexpr uint32_t kExpandRows = 0x0C10C554;       // bitmap_expand_rows(block, out): 1536 bytes of 15/0
    constexpr uint32_t kRandom = 0x0C10AA1C;           // rand_float_abs() -> [0, 1]
    constexpr uint32_t kCopyWords = 0x0C10C6E6;        // util_copy_words_384(source, destination)
    constexpr uint32_t kFillWords = 0x0C10CA66;        // util_fill_words_384(destination, pattern)
    constexpr uint32_t kRemembered = 0x0C285628;       // the picture of the previous step
    constexpr uint32_t kWidth = 48, kPixels = 1536;
    constexpr float kPixelScale = 1536.0f;
    constexpr int32_t kRandomPixels = 350;
    constexpr uint32_t kFullStep = 9, kAppearFirstStep = 1, kDisappearFullStep = 8;
    constexpr uint8_t kLit = 15, kDark = 0;

    gfx::vector_unit::require_single_moves("vmu_screen_dissolve entered with FPSCR.SZ=1");
    const uint32_t stage = step & 0xFF;
    if (static_cast<int32_t>(stage) <= 0) return;
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    if (static_cast<int32_t>(stage) >= static_cast<int32_t>(kFullStep)) {
        call_game(kExpandRows, block, screen);
        return;
    }
    // A random index of exactly 1536 (rand_float_abs can return 1.0) reads the byte just past the picture, which in
    // the original is the low byte of its saved return address.
    store<uint32_t>(frame[kSavedReturn], g_cpu.pr);
    const uint32_t picture = frame[kLocalPicture];
    call_game(kExpandRows, block, picture);

    const auto light_remembered = [&] {
        for (uint32_t row = 0; row < kPixels; row += kWidth) {
            for (uint32_t column = 0; column < kWidth; ++column) {
                if (load<int8_t>(kRemembered + row + column) != 0) store<uint8_t>(screen + row + column, kLit);
            }
        }
    };
    const auto scatter = [&](uint8_t value) {
        for (int32_t i = 0; i < kRandomPixels; ++i) {
            const uint32_t pixel = op_ftrc(call_game<float>(kRandom) * kPixelScale);
            g_cpu.fpul = pixel;
            if (load<uint8_t>(picture + pixel) != 0) store<uint8_t>(screen + pixel, value);
        }
    };

    if (disappearing != 0) {
        if (stage == kDisappearFullStep) {
            call_game(kExpandRows, block, screen);
        } else {
            light_remembered();
        }
        scatter(kDark);
    } else {
        if (stage == kAppearFirstStep) {
            call_game(kFillWords, kRemembered, 0u);
        } else {
            light_remembered();
        }
        scatter(kLit);
    }
    call_game(kCopyWords, screen, kRemembered);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10C73E, vmu_screen_dissolve, game::match::vmu_screen_dissolve)
