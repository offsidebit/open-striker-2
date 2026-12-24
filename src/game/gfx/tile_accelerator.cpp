// Tile accelerator (TA) and PVR support routines: DMA channel reset, clip rectangle, polygon flag words and the
// default TA state. Several words below are shadows of PVR registers kept in game RAM (0x0C23Axxx); the
// hardware itself is only touched through the G2 DMA protection register and the SH-4 DMA controller.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// --- SH-4 DMA controller, channel 2 (the TA/PVR DMA channel) ---------------------------

constexpr uint32_t kDmaSar2 = 0xFFA00020;    // source address
constexpr uint32_t kDmaChcr2 = 0xFFA0002C;   // channel control
constexpr uint32_t kDmaOr = 0xFFA00040;      // operation register
constexpr uint32_t kDmaChcr2Reset = 0x1201;
constexpr uint32_t kDmaOrEnable = 0x8201;    // master enable, priority mode
constexpr uint32_t kDmaOrRetryDelay = 0x10000;

// --- G2 bus DMA protection ----------------------------------------------------------

constexpr uint32_t kSbG2Apro = 0xA05F78BC;   // SB_G2APRO: allowed G2 DMA address range
constexpr uint32_t kG2AproShadow = 0x0C18AB60;
constexpr uint32_t kG2AproKey = 0x46590000;  // the register only accepts writes carrying this key
constexpr uint32_t kG2AddressMask = 0x07F00000;
constexpr uint32_t kG2AddressShift = 20;     // 1 MiB granules
constexpr uint32_t kG2StartFieldShift = 8;

// --- TA command stream ---------------------------------------------------------------

constexpr uint32_t kTaWritePointerVariable = 0x0C1BAF24;  // holds the address the next TA word is written to
constexpr uint32_t kTaHeaderCommand = 0x00800000;
constexpr uint32_t kTaListWritePointers = 0x0C20F398;     // pointer to an array of per-list write pointers
constexpr uint32_t kTaListStartPointers = 0x0C20F3E4;     // array of per-list start pointers
constexpr uint32_t kTaInitFlag = 0x0C18AD44;

// --- Clip rectangle -------------------------------------------------------------------

constexpr uint32_t kClipErrorResult = 0xDDDD;
constexpr int32_t kClipLimit = 0x7FF;
constexpr uint32_t kTaMode = 0x0C23A680;
constexpr uint32_t kTaModeNeedsEvenCoordinates = 4;
constexpr uint32_t kClipRegisterX = 0x0C23A910;           // shadow of PVR register 0x910: x1 << 16 | x0
constexpr uint32_t kClipRegisterY = 0x0C23A914;           // shadow of PVR register 0x914: y1 << 16 | y0
constexpr uint32_t kTileCountMinus1 = 0x0C23A840;

// --- Polygon ISP/TSP flag word -----------------------------------------------------------

constexpr uint32_t kIspFlagWord = 0x0C23A808;
constexpr uint32_t kIspFlagWordNext = 0x0C23A80C;
constexpr uint32_t kIspModeMask = 7;
constexpr uint32_t kIspModeShift = 24;
constexpr uint32_t kIspFlagA = 0x10000000, kIspFlagB = 0x08000000;
constexpr uint32_t kIspWordDefault = 0x01000000;  // value the default state leaves in the flag word
constexpr uint32_t kIspBitTextured = 0x02000000, kIspBitSecondary = 0x01000000, kIspBitOpaqueExtra = 0x00400000;

// --- Default TA state (a small block of words at 0x0C23A700) ---------------------------------

constexpr uint32_t kDefaultBlock = 0x0C23A700;

}  // namespace

// Resets DMA channel 2 and enables the DMA controller, waiting for the enable bit to read back.
void dma_reset_ch2() {
    bus::store<uint32_t>(kDmaSar2, 0);
    bus::store<uint32_t>(kDmaChcr2, kDmaChcr2Reset);
    bus::store<uint32_t>(kDmaOr, kDmaOrEnable);
    while (bus::load<uint32_t>(kDmaOr) != kDmaOrEnable) {
        for (volatile uint32_t delay = 0; delay < kDmaOrRetryDelay; delay = delay + 1) {}
        bus::store<uint32_t>(kDmaOr, kDmaOrEnable);
    }
}

// Writes a TA header word, (param << 16) | 0x00800000, at the TA write pointer. The first argument is not used.
void ta_write_header_word(uint32_t /*unused*/, uint32_t param) {
    bus::store<uint32_t>(bus::load<uint32_t>(kTaWritePointerVariable), (param << 16) | kTaHeaderCommand);
}

// Composes the G2 DMA protection register from two addresses: bits 20..26 of `first` become the start field
// (bits 8..14), bits 20..26 of `second` the end field (bits 0..6); the key is added and the value is written to
// SB_G2APRO and to its shadow. Returns 0.
int32_t sb_g2apro_set(uint32_t first, uint32_t second) {
    const uint32_t start = ((first & kG2AddressMask) >> kG2AddressShift) << kG2StartFieldShift;
    const uint32_t end = (second & kG2AddressMask) >> kG2AddressShift;
    const uint32_t value = start | end | kG2AproKey;
    bus::store<uint32_t>(kSbG2Apro, value);
    bus::store<uint32_t>(kG2AproShadow, value);
    return 0;
}

// Callbacks of the Katana library that do nothing in this build. kmiExCallBackFunc runs callback i of the table
// 0C23A88C for event bit i of 0C23A90C; this one fills slot 0 (render done, bit 0x01) and slot 5 (TA list done,
// bit 0x20).
void km_empty_callback() {}

// Validates and stores the clip rectangle (x0, y0)-(x1, y1) in the two clip register shadows. Returns 0, or
// 0xDDDD for an inverted rectangle. The maxima are limited to 2047; in TA mode 4 the minima are moved up by
// one and all four values are made even.
int32_t ta_set_clip_rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (x0 > x1 || y0 > y1) return kClipErrorResult;
    if (x1 > kClipLimit) x1 = kClipLimit;
    if (y1 > kClipLimit) y1 = kClipLimit;
    if (bus::load<uint32_t>(kTaMode) == kTaModeNeedsEvenCoordinates) {
        x0 += 1;
        y0 += 1;
        x1 &= ~1;
        y1 &= ~1;
        x0 &= ~1;
        y0 &= ~1;
    }
    const auto pack = [](int32_t high, int32_t low) {
        return ((static_cast<uint32_t>(high) & kClipLimit) << 16) | (static_cast<uint32_t>(low) & kClipLimit);
    };
    bus::store<uint32_t>(kClipRegisterX, pack(x1, x0));
    bus::store<uint32_t>(kClipRegisterY, pack(y1, y0));
    return 0;
}

// Stores `count - 1` (the tile count minus one). Returns 0.
int32_t ta_set_tile_count_minus1(int32_t count) {
    bus::store<int32_t>(kTileCountMinus1, count - 1);
    return 0;
}

// Texture size (1, 2, 4, ... 1024 texels, the smaller of the two arguments) to log2; 3 for anything else.
int32_t tex_size_log2_code(int32_t width, int32_t height) {
    constexpr int32_t kUnknownSizeCode = 3;
    constexpr int32_t kLargestSize = 1024;
    const int32_t size = width >= height ? height : width;
    if (size < 1 || size > kLargestSize || (size & (size - 1)) != 0) return kUnknownSizeCode;
    int32_t code = 0;
    while ((1 << code) < size) ++code;
    return code;
}

// Number of words written so far to TA list `list`: (write pointer - start pointer) / 4, rounded toward zero.
int32_t ta_list_remaining_words(int32_t list) {
    const uint32_t offset = static_cast<uint32_t>(list) << 2;
    const int32_t written = bus::load<int32_t>(bus::load<uint32_t>(kTaListWritePointers) + offset);
    const int32_t start = bus::load<int32_t>(kTaListStartPointers + offset);
    int32_t difference = static_cast<int32_t>(static_cast<uint32_t>(written) - static_cast<uint32_t>(start));
    if (difference < 0) difference = static_cast<int32_t>(static_cast<uint32_t>(difference) + 3);
    return difference >> 2;
}

int32_t ta_get_init_state() { return bus::load<int32_t>(kTaInitFlag); }

// Builds the ISP flag word from the mode (bits 24..26) and two optional flags; the original always stores the
// mode first and then ORs the flags in.
void ta_set_isp_flags(uint32_t mode, uint32_t flagB, uint32_t flagA) {
    bus::store<uint32_t>(kIspFlagWord, (mode & kIspModeMask) << kIspModeShift);
    if (flagA != 0) bus::store<uint32_t>(kIspFlagWord, bus::load<uint32_t>(kIspFlagWord) | kIspFlagA);
    if (flagB != 0) bus::store<uint32_t>(kIspFlagWord, bus::load<uint32_t>(kIspFlagWord) | kIspFlagB);
}

// Classifies a polygon type 1..4 from the ISP bits: 1 when the textured bit is clear; otherwise 2, +1 for the
// secondary bit and +1 when the third bit is clear.
int32_t ta_classify_polygon_type(uint32_t ispBits) {
    if ((ispBits & kIspBitTextured) == 0) return 1;
    int32_t type = 2;
    if (ispBits & kIspBitSecondary) type += 1;
    if ((ispBits & kIspBitOpaqueExtra) == 0) type += 1;
    return type;
}

// Writes the default TA state: four control words, then three records of three words (a float, a float of about
// 1e-5, and opaque black) at +0x10, +0x20 and +0x30; the small float is also copied to the word after the ISP
// flag word, and the ISP flag word gets its default. Returns 0.
int32_t ta_init_default_state() {
    constexpr uint32_t kWord0 = 0x80800000, kWord1 = 0x20800000, kWord3 = 0x40000000;  // +0, +4, +0xC and +0x20
    constexpr uint32_t kFloat260 = 0x43820000;   // 260.0f
    constexpr uint32_t kFloatSmall = 0x3727C5AC; // about 1e-5
    constexpr uint32_t kColorBlack = 0xFF000000; // opaque black
    constexpr uint32_t kFloat150 = 0x43160000;   // 150.0f
    constexpr uint32_t kFloat560 = 0x440C0000;   // 560.0f
    const WordBlock block(kDefaultBlock);   // word index = offset / 4
    block.set_word(0, kWord0);
    block.set_word(1, kWord1);
    block.set_word(2, 0);
    block.set_word(3, kWord3);
    block.set_word(4, kFloat260);
    block.set_word(5, kFloatSmall);
    block.set_word(6, kColorBlack);
    block.set_word(7, kFloat150);
    block.set_word(8, kWord3);
    block.set_word(9, kFloatSmall);
    block.set_word(10, kColorBlack);
    block.set_word(11, kFloat560);
    block.set_word(12, kFloat260);
    block.set_word(13, kFloatSmall);
    block.set_word(14, kColorBlack);
    bus::store<uint32_t>(kIspFlagWordNext, block.word(5));  // the small float, copied
    bus::store<uint32_t>(kIspFlagWord, kIspWordDefault);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025930, dma_reset_ch2, game::gfx::dma_reset_ch2)
VS2_GAME_FUNCTION(0x0C026150, ta_write_header_word, game::gfx::ta_write_header_word)
VS2_GAME_FUNCTION(0x0C0436C8, sb_g2apro_set, game::gfx::sb_g2apro_set)
VS2_GAME_FUNCTION(0x0C04A072, km_render_done_callback, game::gfx::km_empty_callback)
VS2_GAME_FUNCTION(0x0C04A0A8, km_list_done_callback, game::gfx::km_empty_callback)
// 0C04A0B0 pvr_wait_callback is the same empty callback, but the port overrides it as an idle point
// (src/port/idle.cpp), so it is not bound here.
VS2_GAME_FUNCTION(0x0C04B082, ta_set_clip_rect, game::gfx::ta_set_clip_rect)
VS2_GAME_FUNCTION(0x0C04B386, ta_set_tile_count_minus1, game::gfx::ta_set_tile_count_minus1)
VS2_GAME_FUNCTION(0x0C04DD80, tex_size_log2_code, game::gfx::tex_size_log2_code)
VS2_GAME_FUNCTION(0x0C050472, ta_list_remaining_words, game::gfx::ta_list_remaining_words)
VS2_GAME_FUNCTION(0x0C051508, ta_get_init_state, game::gfx::ta_get_init_state)
VS2_GAME_FUNCTION(0x0C052660, ta_set_isp_flags, game::gfx::ta_set_isp_flags)
VS2_GAME_FUNCTION(0x0C05268A, ta_classify_polygon_type, game::gfx::ta_classify_polygon_type)
VS2_GAME_FUNCTION(0x0C05270C, ta_init_default_state, game::gfx::ta_init_default_state)
