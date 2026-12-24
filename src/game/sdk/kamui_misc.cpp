// Two small Kamui (Katana SDK) helpers: the size code of a texture side, and the dummy translucent object the
// region array points empty tiles at.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::sdk {

// kmiConvertUVnum: the 3-bit size code of a texture side of 8..1024 texels (8 -> 0, 16 -> 1, ... 1024 -> 7); any
// other value is returned unchanged.
uint32_t kmiConvertUVnum(uint32_t texels) {
    switch (texels) {
        case 8: return 0;
        case 16: return 1;
        case 32: return 2;
        case 64: return 3;
        case 128: return 4;
        case 256: return 5;
        case 512: return 6;
        case 1024: return 7;
        default: return texels;
    }
}

// kmiCreateDummyTranslucentObject: writes, at `address` in video memory, an object list entry pointing at the
// parameters right after it (in words from `base`) and a dummy translucent triangle strip of three vertices
// (half-transparent red, green and blue corners at x = 0, 1280, 2560). Returns `address`.
uint32_t kmiCreateDummyTranslucentObject(uint32_t address, uint32_t base) {
    gfx::vector_unit::require_single_moves("kmiCreateDummyTranslucentObject entered with FPSCR.SZ=1");
    constexpr uint32_t kVideoMemory = 0xA5000000;
    constexpr uint32_t kStripEntry = 0x80200000, kEndOfList = 0xF0000000;
    constexpr uint32_t kIspWord = 0x00800000, kTspWord = 0x24900000;
    constexpr uint32_t kZero = 0x00000000;                 // 0.0f
    constexpr uint32_t kDepth = 0x2EDBE6FF;                // tiny positive z (about 1e-10)
    constexpr uint32_t kX1 = 0x44A00000, kX2 = 0x45200000;   // 1280.0f, 2560.0f
    constexpr uint32_t kBlue = 0x800000FF, kGreen = 0x8000FF00, kRed = 0x80FF0000;
    const uint32_t object = kVideoMemory | address;
    bus::store<uint32_t>(object, (((address - base) >> 2) + 2) | kStripEntry);
    bus::store<uint32_t>(object + 4, kEndOfList);
    const uint32_t p = object + 8;
    bus::store<uint32_t>(p, kIspWord);
    bus::store<uint32_t>(p + 4, kTspWord);
    bus::store<uint32_t>(p + 8, 0u);
    bus::store<uint32_t>(p + 12, kZero);
    bus::store<uint32_t>(p + 16, kZero);
    bus::store<uint32_t>(p + 20, kDepth);
    bus::store<uint32_t>(p + 24, kRed);
    bus::store<uint32_t>(p + 28, kZero);
    bus::store<uint32_t>(p + 32, kX1);
    bus::store<uint32_t>(p + 36, kDepth);
    bus::store<uint32_t>(p + 40, kGreen);
    bus::store<uint32_t>(p + 44, kX2);
    bus::store<uint32_t>(p + 48, kZero);
    bus::store<uint32_t>(p + 52, kDepth);
    bus::store<uint32_t>(p + 56, kBlue);
    return address;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04E700, kmiConvertUVnum, game::sdk::kmiConvertUVnum)
VS2_GAME_FUNCTION(0x0C058E82, kmiCreateDummyTranslucentObject, game::sdk::kmiCreateDummyTranslucentObject)
