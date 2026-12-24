// Display mode initialisation: from a video mode index, a flag word and a tile count, sets up the Kamui layer, the
// display configuration, the default render states, the viewport and the tile accelerator, with interrupts masked
// (level 14) over the whole sequence.
//
// The original is the shared body at 0C025D50, entered from 0C025F80 by a branch that clears r7 (its callees see that
// register as the original leaves it). It sets GBR to the graphics library's data block before resetting DMA
// channel 2 and leaves it there.
#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "sdk/functions.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kModeIsZero = 0x0C1AC0F0;         // word: 1 when the mode index is 0
constexpr uint32_t kStretchEnabled = 0x0C1AC0F4;     // word: 1 for modes 24..27
constexpr uint32_t kNewBusRevision = 0x0C1AC098;     // word: 1 when SB_SBREV >= 8
constexpr uint32_t kBusRevision = 0xA05F689C;        // SB_SBREV
constexpr int32_t kRevisionThreshold = 8;
constexpr uint32_t kLibraryData = 0x0C20E180;        // GBR of the graphics library; +40 float 1.0, +68 word cleared
constexpr uint32_t kDisplayMode = 0x0C1BED44;        // int16 +4 width, +6 height, +8/+10 flags from the flag word
constexpr uint32_t kFlagWideFlag = 128, kFlagDoubleFlag = 32768, kFlagClipModeBits = 15;
constexpr uint32_t kClipModes = 0x0C129E38;          // u32 per clip mode bits
constexpr uint32_t kClipMode = 0x0C1AC110;
constexpr uint32_t kModeTable = 0x0C129CE8;          // 12-byte entries: +0 Kamui mode, +4 config, +8/+10 size
constexpr uint32_t kModeEntryBytes = 12;
constexpr uint32_t kPackedColoursState = 0x0C1BAF40, kPolygonHeaderState = 0x0C1BE580;
constexpr uint32_t kDefaultState = 0x0C1BEB80;
constexpr uint32_t kTileCount = 0x0C1AC0F8;
constexpr uint32_t kBuiltinTextureLoaded = 0x0C1AC118;
constexpr uint32_t kQueueAddressControl0 = 0xFF000038, kQueueAddressControl1 = 0xFF00003C;
constexpr uint32_t kQueueArea = 12;                  // QACR: store queues to area 3 (the TA)
constexpr uint32_t kContextBlockParameter = 0x00200000;
constexpr int32_t kMaxDoubledHeight = 480;

// Words and floats the original resets (in its order).
constexpr uint32_t kResetWordA = 0x0C1BEB84, kResetMinusOne = 0x0C1BED38, kResetWordB = 0x0C1BED40;
constexpr uint32_t kResetWordC = 0x0C1BED50, kResetWordD = 0x0C1BED34;
constexpr uint32_t kResetFloats = 0x0C1BED64, kResetWords = 0x0C1BED54;
constexpr float kCullValue = 0x1.999998p-3f;         // 0.2f (0x3E4CCCCC), for pvr_set_reg_0x78 (FPU_CULL_VAL)

constexpr uint32_t kGfxStoreGlobalWordInField4 = 0x0C025920;

// The compiler kept a branch on a register that is always 0 here: the doubled-height viewport is never taken.
constexpr bool kDoubledHeightViewport = false;

}  // namespace

// gfx_init_mode: returns the status register after unmasking interrupts (the original leaves it in r0).
uint32_t init_display_mode(uint32_t mode, uint32_t flags, uint32_t tileCount) {
    Sh4Ctx& cpu = g_cpu;
    cpu.r[7] = 0;
    loop_back_edge(0x0C025D50);   // the entry branch into the shared body is a safe point of the original

    bus::store<uint32_t>(kModeIsZero, 0);
    if (mode == 0) bus::store<uint32_t>(kModeIsZero, 1);
    bus::store<uint32_t>(kStretchEnabled, 0);
    if (mode == 25 || mode == 24 || mode == 26 || mode == 27) bus::store<uint32_t>(kStretchEnabled, 1);

    set_interrupt_mask(14);
    bus::store<uint32_t>(kNewBusRevision,
                    static_cast<int32_t>(bus::load<uint32_t>(kBusRevision)) >= kRevisionThreshold ? 1 : 0);
    cpu.gbr = kLibraryData;
    call::dma_reset_ch2();   // r4 as the original leaves it

    bus::store<uint16_t>(kDisplayMode + 8, 0);
    bus::store<uint16_t>(kDisplayMode + 10, 0);
    if (flags & kFlagWideFlag) bus::store<uint16_t>(kDisplayMode + 8, 1);
    if (flags & kFlagDoubleFlag) bus::store<uint16_t>(kDisplayMode + 10, 1);

    const uint32_t entryOffset = kModeEntryBytes * mode;
    bus::store<uint32_t>(kClipMode, bus::load<uint32_t>(kClipModes + 4 * (flags & kFlagClipModeBits)));
    uint32_t keptEntryOffset = entryOffset;
    call::gfx_init_kamui_mode(bus::load<uint32_t>(kModeTable + entryOffset));
    if (bus::load<uint32_t>(kStretchEnabled) == 1) call::sdk_table_set_entry_9(kGfxStoreGlobalWordInField4);

    const uint32_t entry = keptEntryOffset + kModeTable;
    const int32_t wide = bus::load<int16_t>(kDisplayMode + 8), doubled = bus::load<int16_t>(kDisplayMode + 10);
    call::gfx_apply_display_config(bus::load<uint32_t>(entry + 4), bus::load<uint32_t>(kClipMode), wide, doubled);
    bus::store<uint16_t>(kDisplayMode + 4, bus::load<uint16_t>(entry + 8));
    bus::store<uint16_t>(kDisplayMode + 6, bus::load<uint16_t>(entry + 10));
    call::gfx_state_default_to_packed_colours(kPackedColoursState);
    keptEntryOffset = kPolygonHeaderState;
    call::gfx_state_default_to_polygon_header(kPolygonHeaderState);
    bus::store<uint32_t>(kDefaultState, keptEntryOffset);

    bus::store<uint32_t>(kResetWordA, 0);
    bus::store<int32_t>(kResetMinusOne, -1);
    bus::store<uint32_t>(kResetWordB, 0);
    bus::store<uint32_t>(kResetWordC, 0);
    bus::store<uint32_t>(kResetWordD, 0);
    for (uint32_t i = 0; i < 4; ++i) bus::store<float>(kResetFloats + 4 * i, 0.0f);
    for (uint32_t i = 0; i < 4; ++i) bus::store<uint32_t>(kResetWords + 4 * i, 0);
    cpu.fr.f[3] = 1.0f;   // the original's fr3 keeps it
    bus::store<float>(kLibraryData + 40, cpu.fr.f[3]);
    bus::store<uint32_t>(kLibraryData + 68, 0);

    const int32_t height = bus::load<int16_t>(kDisplayMode + 6);
    const int32_t width = bus::load<int16_t>(kDisplayMode + 4);
    cpu.fpul = static_cast<uint32_t>(width);
    if (kDoubledHeightViewport) {
        int32_t shownHeight = height;
        if (bus::load<int16_t>(kDisplayMode + 10) == 1) {
            shownHeight += shownHeight;
            if (shownHeight > kMaxDoubledHeight) shownHeight = kMaxDoubledHeight;
        }
        cpu.fpul = static_cast<uint32_t>(shownHeight);
        call::gfx_set_viewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(shownHeight));
    } else {
        cpu.fpul = static_cast<uint32_t>(height);
        call::gfx_set_viewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    }
    call::pvr_set_reg_0x78(kCullValue);

    bus::store<uint32_t>(kQueueAddressControl0, kQueueArea);
    bus::store<uint32_t>(kQueueAddressControl1, kQueueArea);
    bus::store<uint32_t>(kTileCount, tileCount);
    call::ta_set_tile_count_minus1(tileCount);
    call::gfx_setup_ctx_block(kContextBlockParameter);
    call::gfx_set_fn_pair(0u);

    bus::store<uint32_t>(kBuiltinTextureLoaded, 0);
    return set_interrupt_mask(0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025F80, gfx_init_mode, game::gfx::init_display_mode)
