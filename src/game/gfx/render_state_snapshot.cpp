// A snapshot of the frame code's display state: the frame buffer read registers of both parities, the frame buffer
// addresses in display order, the clip registers, the frame times and the per-slot list tables, copied into a record
// for the system's timer-reset service (engine/system_calls.cpp jumps here with 0C1AC130).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDisplayRegisters = 0x0C23AACC;   // per parity (32-byte rows): +0 list, +8 292, +12 300, +20 296,
                                                     // +24 304
constexpr uint32_t kFrameTimes = 0x0C23AB64;
constexpr uint32_t kFieldOffsets = 0x0C23A874;       // one word per parity
constexpr uint32_t kRenderEnabled = 0x0C23A9A0;
constexpr uint32_t kFrameBases = 0x0C23A990;         // frame buffer base per parity
constexpr uint32_t kFillingSlot = 0x0C23A9B8;
constexpr uint32_t kFbClipXShadow = 0x0C23A910, kFbClipYShadow = 0x0C23A914;
constexpr uint32_t kListSources = 0x0C23A9DC;        // 16-byte rows per slot: +0 and +4 copied
constexpr uint32_t kSlotWords = 0x0C23AB20;
constexpr uint32_t kSlotCount = 5;

}  // namespace

// gfx_init_render_state_table: fills the record at `table`; returns 0. The original saves five registers (and
// makes no calls).
uint32_t snapshot_display_state(uint32_t table) {
    Sh4Ctx& cpu = g_cpu;
    GuestFrame savedRegisters(20);
    store<uint32_t>(savedRegisters[16], cpu.r[14]);
    store<uint32_t>(savedRegisters[12], cpu.r[13]);
    store<uint32_t>(savedRegisters[8], cpu.r[12]);
    store<uint32_t>(savedRegisters[4], cpu.r[11]);
    store<uint32_t>(savedRegisters[0], cpu.r[10]);

    // Parity 1 goes to the record's first 24 bytes, parity 0 to the next.
    for (uint32_t parity = 0;;) {
        const uint32_t row = kDisplayRegisters + 32 * parity;
        const uint32_t entry = table + 24 * (1 - parity);
        store<uint32_t>(entry + 0, load<uint32_t>(row + 20));
        store<uint32_t>(entry + 4, load<uint32_t>(row + 8));
        store<uint32_t>(entry + 8, load<uint32_t>(row + 0));
        store<uint32_t>(entry + 12, load<uint32_t>(row + 24));
        store<uint32_t>(entry + 16, load<uint32_t>(row + 12));
        store<uint32_t>(entry + 20, load<uint32_t>(kFrameTimes + 36 + 4 * parity));
        store<uint32_t>(table + 60 - 4 * parity, load<uint32_t>(kFieldOffsets + 4 * parity));
        if (++parity >= 2) break;
        loop_back_edge(0x0C04B466);
    }

    // The displayed frame buffer first: the filling slot's parity picks it, swapped when rendering is enabled.
    const uint32_t shownFirst = load<uint32_t>(kRenderEnabled) == 0 ? 48 : 52;
    const uint32_t shownSecond = shownFirst == 48 ? 52 : 48;
    store<uint32_t>(table + shownFirst, load<uint32_t>(kFrameBases + 4 * (load<uint32_t>(kFillingSlot) & 1)));
    store<uint32_t>(table + shownSecond, load<uint32_t>(kFrameBases + 4 * (1 - (load<uint32_t>(kFillingSlot) & 1))));

    store<uint32_t>(table + 64, load<uint32_t>(kFbClipXShadow));
    store<uint32_t>(table + 68, load<uint32_t>(kFbClipYShadow));
    store<uint32_t>(table + 72, load<uint32_t>(kFrameTimes + 8));
    store<uint32_t>(table + 76, load<uint32_t>(kFrameTimes + 12));
    store<uint32_t>(table + 80, load<uint32_t>(kFrameTimes + 28));
    store<uint32_t>(table + 84, load<uint32_t>(kFrameTimes + 32));
    for (uint32_t slot = 0;;) {
        store<uint32_t>(table + 88 + 4 * slot, load<uint32_t>(kListSources + 16 * slot));
        store<uint32_t>(table + 88 + 4 * slot + 20, load<uint32_t>(kListSources + 16 * slot + 4));
        store<uint32_t>(table + 128 + 4 * slot, load<uint32_t>(kSlotWords + 4 * slot));
        store<uint32_t>(table + 148 + 4 * slot, load<uint32_t>(kFrameTimes + 44 + 4 * slot));
        if (++slot >= kSlotCount) break;
        loop_back_edge(0x0C04B56E);
    }
    store<uint32_t>(table + 168, load<uint32_t>(kFrameTimes + 76));
    store<uint32_t>(table + 172, load<uint32_t>(kFrameTimes + 68));
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04B44C, gfx_init_render_state_table, game::gfx::snapshot_display_state)
