// Video timing: the Kamui routine that programs the PowerVR's sync pulse generator (SPG) and video output from a
// timing description passed by value.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "registers.h"

namespace vs2::game::gfx {
namespace {

// The 63-word timing description, passed by value (it starts at the caller's stack pointer). Every field is one
// word; the names follow the register fields they end up in.
class VideoTiming : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t hblank_end() const { return word(0); }
    uint32_t hblank_start() const { return word(1); }
    uint32_t line_length() const { return word(2); }         // SPG_LOAD hcount
    uint32_t vblank_end() const { return word(3); }
    uint32_t vblank_start() const { return word(4); }
    uint32_t frame_lines() const { return word(5); }         // SPG_LOAD vcount
    uint32_t hsync_width() const { return word(6); }
    uint32_t vsync_width() const { return word(7); }
    uint32_t back_porch_width() const { return word(8); }
    uint32_t equalizing_width() const { return word(9); }
    uint32_t ntsc() const { return word(10); }
    uint32_t pal() const { return word(11); }
    uint32_t interlace() const { return word(12); }
    uint32_t out_hsync_polarity() const { return word(13); }
    uint32_t out_vsync_polarity() const { return word(14); }
    uint32_t out_blank_polarity() const { return word(15); }
    uint32_t out_blank_video() const { return word(16); }
    uint32_t out_field_mode() const { return word(17); }
    uint32_t sync_direction() const { return word(18); }
    uint32_t csync_on_hsync() const { return word(19); }
    uint32_t hsync_polarity() const { return word(20); }
    uint32_t vsync_polarity() const { return word(21); }
    uint32_t csync_polarity() const { return word(23); }
    uint32_t force_field2() const { return word(24); }
    uint32_t spg_lock() const { return word(26); }
    uint32_t pixel_double() const { return word(27); }
    uint32_t pixel_clock_delay() const { return word(28); }
    uint32_t vblank_interrupt_in() const { return word(29); }
    uint32_t vblank_interrupt_out() const { return word(30); }
    uint32_t field1_start_line() const { return word(60); }
    uint32_t field2_start_line() const { return word(61); }
    uint32_t start_pixel() const { return word(62); }

private:
    uint32_t word(uint32_t index) const { return load<uint32_t>(at(4 * index)); }
};

}  // namespace

// pvr_set_video_timing: packs the timing description into the library's register images at 0C23A93C..0C23A968
// (SPG_CONTROL, SPG_HBLANK_INT, SPG_VBLANK_INT, SPG_HBLANK, SPG_LOAD, SPG_VBLANK, SPG_WIDTH, VO_CONTROL, VO_STARTX
// and VO_STARTY - the start positions plus the screen offsets at 0C23A6AC/0C23A6B0), keeping the start positions at
// 0C23A6B4..0C23A6BC. Unless 0C23AB48 is 1, with library flag bit 1 set it first waits for the start of a frame
// (the SPG_STATUS scanline leaving 0, then returning to 0). It then writes the registers, the video output blanked;
// FB_R_CTRL gets the pixel-clock divider bit 23 when 0C23A678 bit 0 is set, FB_R_SIZE 0.
void pvr_set_video_timing() {
    constexpr uint32_t kPvrReadRegister = 0x0C058AF6;    // pvr_read_reg(offset) -> value
    constexpr uint32_t kPvrWriteRegister = 0x0C0578EC;   // pvr_write_reg_thunk(offset, value)
    constexpr uint32_t kStartPixel = 0x0C23A6B4, kField1Start = 0x0C23A6B8, kField2Start = 0x0C23A6BC;
    constexpr uint32_t kOffsetX = 0x0C23A6AC, kOffsetY = 0x0C23A6B0;
    constexpr uint32_t kSpgControl = 0x0C23A93C, kSpgHblankInt = 0x0C23A940, kSpgVblankInt = 0x0C23A944;
    constexpr uint32_t kSpgHblank = 0x0C23A948, kSpgLoad = 0x0C23A94C, kSpgVblank = 0x0C23A950;
    constexpr uint32_t kSpgWidth = 0x0C23A954, kVoControl = 0x0C23A960, kVoStartX = 0x0C23A964;
    constexpr uint32_t kVoStartY = 0x0C23A968;
    constexpr uint32_t kSkipFrameWait = 0x0C23AB48, kLibraryFlags = 0x0C23A660, kWaitForFrame = 0x2;
    constexpr uint32_t kTimingChoice = 0x0C23A678, kPixelClockHalf = 0x1;
    constexpr uint32_t kCount11 = 0x7FF, kCount10 = 0x3FF, kWidth7 = 0x7F, kWidth4 = 0xF, kWidth6 = 0x3F;
    constexpr uint32_t kScanlineMask = 0x3FF;
    constexpr uint32_t kBlankVideo = 0x8, kVclkDivider = 0x00800000;
    // PVR register offsets (from the ID register at 005F8000).
    constexpr uint32_t kFbReadControl = 0x44, kFbReadSize = 0x5C;
    constexpr uint32_t kSpgHblankIntReg = 0xC8, kSpgVblankIntReg = 0xCC, kSpgControlReg = 0xD0;
    constexpr uint32_t kSpgHblankReg = 0xD4, kSpgLoadReg = 0xD8, kSpgVblankReg = 0xDC, kSpgWidthReg = 0xE0;
    constexpr uint32_t kVoControlReg = 0xE8, kVoStartXReg = 0xEC, kVoStartYReg = 0xF0;
    constexpr uint32_t kSpgStatusReg = reg::kPvrSpgStatus - reg::kPvrId;
    constexpr uint32_t kFrameBytes = 16;   // r12..r14 and pr
    const VideoTiming timing(g_cpu.r[15]);
    GuestFrame frame(kFrameBytes);

    store<uint32_t>(kStartPixel, timing.start_pixel());
    store<uint32_t>(kField1Start, timing.field1_start_line());
    store<uint32_t>(kField2Start, timing.field2_start_line());
    store<uint32_t>(kSpgControl, timing.vsync_polarity() << 1 | timing.hsync_polarity() | timing.csync_polarity() << 2 |
                                     timing.spg_lock() << 3 | timing.interlace() << 4 | timing.force_field2() << 5 |
                                     timing.ntsc() << 6 | timing.pal() << 7 | timing.sync_direction() << 8 |
                                     timing.csync_on_hsync() << 9);
    store<uint32_t>(kSpgHblank, (timing.hblank_end() & kCount11) << 16 | (timing.hblank_start() & kCount11));
    store<uint32_t>(kSpgHblankInt, (timing.hblank_start() & kCount11) << 16);
    store<uint32_t>(kSpgLoad, (timing.frame_lines() & kCount11) << 16 | (timing.line_length() & kCount11));
    store<uint32_t>(kSpgVblank, (timing.vblank_end() & kCount11) << 16 | (timing.vblank_start() & kCount11));
    store<uint32_t>(kSpgVblankInt,
                    (timing.vblank_interrupt_in() & kCount11) | (timing.vblank_interrupt_out() & kCount11) << 16);
    store<uint32_t>(kSpgWidth, (timing.hsync_width() & kWidth7) | (timing.vsync_width() & kWidth4) << 8 |
                                   (timing.back_porch_width() & kCount10) << 12 |
                                   (timing.equalizing_width() & kWidth7) << 22);
    store<uint32_t>(kVoControl, (timing.out_hsync_polarity() & 1) | (timing.out_vsync_polarity() & 1) << 1 |
                                    (timing.out_blank_polarity() & 1) << 2 | (timing.out_blank_video() & 1) << 3 |
                                    (timing.out_field_mode() & kWidth4) << 4 | (timing.pixel_double() & 1) << 8 |
                                    (timing.pixel_clock_delay() & kWidth6) << 16);
    store<uint32_t>(kVoStartX, load<uint32_t>(kStartPixel) + load<uint32_t>(kOffsetX));
    const uint32_t field1 = load<uint32_t>(kField1Start) + load<uint32_t>(kOffsetY);
    const uint32_t field2 = load<uint32_t>(kField2Start) + load<uint32_t>(kOffsetY);
    store<uint32_t>(kVoStartY, field1 | field2 << 16);

    if (load<uint32_t>(kSkipFrameWait) != 1 && (load<uint32_t>(kLibraryFlags) & kWaitForFrame) != 0) {
        while ((call_game<uint32_t>(kPvrReadRegister, kSpgStatusReg) & kScanlineMask) == 0) {
            loop_back_edge(0x0C05A306);
        }
        while ((call_game<uint32_t>(kPvrReadRegister, kSpgStatusReg) & kScanlineMask) != 0) {
            loop_back_edge(0x0C05A30E);
        }
    }
    const auto write = [](uint32_t offset, uint32_t value) { call_game(kPvrWriteRegister, offset, value); };
    write(kVoControlReg, load<uint32_t>(kVoControl) | kBlankVideo);
    write(kFbReadControl, (load<uint32_t>(kTimingChoice) & kPixelClockHalf) != 0 ? kVclkDivider : 0);
    write(kFbReadSize, 0);
    write(kSpgControlReg, load<uint32_t>(kSpgControl));
    write(kSpgLoadReg, load<uint32_t>(kSpgLoad));
    write(kSpgVblankIntReg, load<uint32_t>(kSpgVblankInt));
    write(kSpgHblankReg, load<uint32_t>(kSpgHblank));
    write(kSpgVblankReg, load<uint32_t>(kSpgVblank));
    write(kSpgWidthReg, load<uint32_t>(kSpgWidth));
    write(kVoStartXReg, load<uint32_t>(kVoStartX));
    write(kVoStartYReg, load<uint32_t>(kVoStartY));
    write(kSpgHblankIntReg, load<uint32_t>(kSpgHblankInt));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C05A120, pvr_set_video_timing, game::gfx::pvr_set_video_timing)
