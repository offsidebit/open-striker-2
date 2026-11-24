// Display mode initialisation: from a video mode index, a flag word and a tile count, sets up the Kamui layer, the
// display configuration, the default render states, the viewport and the tile accelerator, with interrupts masked
// (level 14) over the whole sequence.
//
// The original is the shared body at 0C025D50, entered from 0C025F80 by a branch that clears r7 (its callees see that
// register as the original leaves it). It sets GBR to the graphics library's data block before resetting DMA
// channel 2 and leaves it there.
#include "abi.h"
#include "guest.h"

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

constexpr uint32_t kDmaResetChannel2 = 0x0C025930;
constexpr uint32_t kGfxInitKamuiMode = 0x0C04A18C;
constexpr uint32_t kSdkTableSetEntry9 = 0x0C04A058;
constexpr uint32_t kGfxStoreGlobalWordInField4 = 0x0C025920;
constexpr uint32_t kGfxApplyDisplayConfig = 0x0C04A21C;
constexpr uint32_t kStateDefaultToPackedColours = 0x0C025BF0, kStateDefaultToPolygonHeader = 0x0C025B20;
constexpr uint32_t kGfxSetViewport = 0x0C02AFE0;
constexpr uint32_t kPvrSetReg0x78 = 0x0C04AD3A;
constexpr uint32_t kTaSetTileCountMinus1 = 0x0C04B386;
constexpr uint32_t kGfxSetupCtxBlock = 0x0C0262B0;
constexpr uint32_t kGfxSetFnPair = 0x0C026B80;

// The compiler kept a branch on a register that is always 0 here: the doubled-height viewport is never taken.
constexpr bool kDoubledHeightViewport = false;

}  // namespace

// gfx_init_mode: returns the status register after unmasking interrupts (the original leaves it in r0).
uint32_t init_display_mode(uint32_t mode, uint32_t flags, uint32_t tileCount) {
    Sh4Ctx& cpu = g_cpu;
    cpu.r[7] = 0;
    loop_back_edge(0x0C025D50);   // the entry branch into the shared body is a safe point of the original
    GuestFrame frame(40);   // r14..r9, fr15, pr, then two local words
    store<uint32_t>(frame[36], cpu.r[14]);
    store<uint32_t>(frame[32], cpu.r[13]);
    store<uint32_t>(frame[28], cpu.r[12]);
    store<uint32_t>(frame[24], cpu.r[11]);
    store<uint32_t>(frame[20], cpu.r[10]);
    store<uint32_t>(frame[16], cpu.r[9]);
    store<uint32_t>(frame[12], cpu.fr.u[15]);
    store<uint32_t>(frame[8], cpu.pr);
    store<uint32_t>(frame[4], tileCount);

    store<uint32_t>(kModeIsZero, 0);
    if (mode == 0) store<uint32_t>(kModeIsZero, 1);
    store<uint32_t>(kStretchEnabled, 0);
    if (mode == 25 || mode == 24 || mode == 26 || mode == 27) store<uint32_t>(kStretchEnabled, 1);

    set_interrupt_mask(14);
    store<uint32_t>(kNewBusRevision,
                    static_cast<int32_t>(load<uint32_t>(kBusRevision)) >= kRevisionThreshold ? 1 : 0);
    cpu.gbr = kLibraryData;
    call_game(kDmaResetChannel2, kNewBusRevision);   // r4 as the original leaves it

    store<uint16_t>(kDisplayMode + 8, 0);
    store<uint16_t>(kDisplayMode + 10, 0);
    if (flags & kFlagWideFlag) store<uint16_t>(kDisplayMode + 8, 1);
    if (flags & kFlagDoubleFlag) store<uint16_t>(kDisplayMode + 10, 1);

    const uint32_t entryOffset = kModeEntryBytes * mode;
    store<uint32_t>(kClipMode, load<uint32_t>(kClipModes + 4 * (flags & kFlagClipModeBits)));
    store<uint32_t>(frame[0], entryOffset);
    call_game(kGfxInitKamuiMode, load<uint32_t>(kModeTable + entryOffset));
    if (load<uint32_t>(kStretchEnabled) == 1) call_game(kSdkTableSetEntry9, kGfxStoreGlobalWordInField4, 0u);

    const uint32_t entry = load<uint32_t>(frame[0]) + kModeTable;
    const int32_t wide = load<int16_t>(kDisplayMode + 8), doubled = load<int16_t>(kDisplayMode + 10);
    call_game(kGfxApplyDisplayConfig, load<uint32_t>(entry + 4), load<uint32_t>(kClipMode), wide, doubled);
    store<uint16_t>(kDisplayMode + 4, load<uint16_t>(entry + 8));
    store<uint16_t>(kDisplayMode + 6, load<uint16_t>(entry + 10));
    call_game(kStateDefaultToPackedColours, kPackedColoursState);
    store<uint32_t>(frame[0], kPolygonHeaderState);
    call_game(kStateDefaultToPolygonHeader, kPolygonHeaderState);
    store<uint32_t>(kDefaultState, load<uint32_t>(frame[0]));

    store<uint32_t>(kResetWordA, 0);
    store<int32_t>(kResetMinusOne, -1);
    store<uint32_t>(kResetWordB, 0);
    store<uint32_t>(kResetWordC, 0);
    store<uint32_t>(kResetWordD, 0);
    for (uint32_t i = 0; i < 4; ++i) store<float>(kResetFloats + 4 * i, 0.0f);
    for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(kResetWords + 4 * i, 0);
    cpu.fr.f[3] = 1.0f;   // the original's fr3 keeps it
    store<float>(kLibraryData + 40, cpu.fr.f[3]);
    store<uint32_t>(kLibraryData + 68, 0);

    const int32_t height = load<int16_t>(kDisplayMode + 6);
    const int32_t width = load<int16_t>(kDisplayMode + 4);
    cpu.fpul = static_cast<uint32_t>(width);
    if (kDoubledHeightViewport) {
        int32_t shownHeight = height;
        if (load<int16_t>(kDisplayMode + 10) == 1) {
            shownHeight += shownHeight;
            if (shownHeight > kMaxDoubledHeight) shownHeight = kMaxDoubledHeight;
        }
        cpu.fpul = static_cast<uint32_t>(shownHeight);
        call_game(kGfxSetViewport, 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(shownHeight));
    } else {
        cpu.fpul = static_cast<uint32_t>(height);
        call_game(kGfxSetViewport, 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    }
    call_game(kPvrSetReg0x78, kCullValue);

    store<uint32_t>(kQueueAddressControl0, kQueueArea);
    store<uint32_t>(kQueueAddressControl1, kQueueArea);
    store<uint32_t>(kTileCount, load<uint32_t>(frame[4]));
    call_game(kTaSetTileCountMinus1, load<uint32_t>(frame[4]));
    call_game(kGfxSetupCtxBlock, kContextBlockParameter);
    call_game(kGfxSetFnPair, 0u);

    store<uint32_t>(kBuiltinTextureLoaded, 0);
    return set_interrupt_mask(0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025F80, gfx_init_mode, game::gfx::init_display_mode)
