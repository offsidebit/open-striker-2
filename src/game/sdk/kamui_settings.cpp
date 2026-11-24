// Kamui (libninja km*) settings written to PVR registers: palette format, palette RAM, fog table, and the packed
// colours of a render state kept in the Kamui state block.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kPvrWriteReg = 0x0C058AC4;         // pvr_write_reg(offset, value)
constexpr uint32_t kPaletteRamControl = 0x108;        // PAL_RAM_CTRL
constexpr uint32_t kPaletteRam = 0x1000;              // PALETTE_RAM, 1024 words
constexpr uint32_t kPaletteEntries = 1024;
constexpr uint32_t kFogTable = 0x200;                 // FOG_TABLE, 128 words
constexpr uint32_t kFogEntries = 128;
constexpr uint32_t kPaletteFormat = 0x0C23A6F8;       // the format last set

constexpr float kByteScale = 255.0f;
constexpr uint32_t kByteMask = 255;

// The packed colours in the Kamui state block (gfx_scale_float_to_int).
constexpr uint32_t kPackedColour = 0x0C23A814, kPackedOffsetColour = 0x0C23A818;
constexpr uint32_t kCopiedWords = 0x0C23A7FC;         // three words copied from the render state
constexpr uint32_t kStateColour = 112, kStateOffsetColour = 128, kStateCopiedWords = 148;

// Each component of the four floats at `components` times 255, truncated, and packed as bytes 3..0 of a word. The
// truncated values are not masked: what does not fit in a byte overlaps the next one, as in the original.
uint32_t pack_components(uint32_t components) {
    uint32_t packed = 0;
    for (uint32_t i = 0; i < 4; ++i)
        packed |= op_ftrc(load<float>(components + 4 * i) * kByteScale) << (24 - 8 * i);
    return packed;
}

}  // namespace

// kmSetPaletteMode: sets the palette RAM format (0..3; anything else is ignored). Returns 0.
int32_t km_set_palette_mode(uint32_t format) {
    const GuestFrame frame(8);   // saved r14 and pr
    store<uint32_t>(frame[4], g_cpu.r[14]);
    store<uint32_t>(frame[0], g_cpu.pr);
    if ((format & ~3u) == 0) {
        store<uint32_t>(kPaletteFormat, format);
        call_game(kPvrWriteReg, kPaletteRamControl, format);
    }
    return 0;
}

// kmSetPaletteData: writes the 1024 palette words at `palette` to the PVR's palette RAM. Returns 0.
int32_t km_set_palette_data(uint32_t palette) {
    const GuestFrame frame(24);  // saved r14, r13, r12, r11, r10 and pr
    store<uint32_t>(frame[20], g_cpu.r[14]);
    store<uint32_t>(frame[16], g_cpu.r[13]);
    store<uint32_t>(frame[12], g_cpu.r[12]);
    store<uint32_t>(frame[8], g_cpu.r[11]);
    store<uint32_t>(frame[4], g_cpu.r[10]);
    store<uint32_t>(frame[0], g_cpu.pr);
    for (uint32_t entry = 0;;) {
        call_game(kPvrWriteReg, kPaletteRam + 4 * entry, load<uint32_t>(palette + 4 * entry));
        if (++entry >= kPaletteEntries) break;
        loop_back_edge(0x0C04AEB6);
    }
    return 0;
}

// kmSetFogTable (the library's implementation): writes the 128 fog densities at `table` (floats 0..1) to the PVR's
// fog table, from the last entry down. Each register holds a density byte and, below it, the next entry's; the
// last entry is paired with itself. Returns 0.
int32_t km_write_fog_table(uint32_t table) {
    const GuestFrame frame(32);  // saved r14, r13, r12, r11, r10, r9, fr15 and pr
    store<uint32_t>(frame[28], g_cpu.r[14]);
    store<uint32_t>(frame[24], g_cpu.r[13]);
    store<uint32_t>(frame[20], g_cpu.r[12]);
    store<uint32_t>(frame[16], g_cpu.r[11]);
    store<uint32_t>(frame[12], g_cpu.r[10]);
    store<uint32_t>(frame[8], g_cpu.r[9]);
    store<uint32_t>(frame[4], g_cpu.fr.u[15]);
    store<uint32_t>(frame[0], g_cpu.pr);
    const auto density = [table](uint32_t entry) {
        return op_ftrc(load<float>(table + 4 * entry) * kByteScale) & kByteMask;
    };
    uint32_t next = density(kFogEntries - 1);
    for (uint32_t entry = kFogEntries;;) {
        --entry;
        const uint32_t current = density(entry);
        call_game(kPvrWriteReg, kFogTable + 4 * entry, ((current << 8) | next) & 0xFFFF);
        next = current;
        if (entry == 0) break;
        loop_back_edge(0x0C04ADFE);
    }
    return 0;
}

// Packs the colour and offset colour of the render state `state` (four floats 0..1 each, at +112 and +128) into
// the Kamui state block and copies its three words at +148 there. Returns 0.
int32_t gfx_scale_float_to_int(uint32_t state) {
    store<uint32_t>(kPackedColour, pack_components(state + kStateColour));
    store<uint32_t>(kPackedOffsetColour, pack_components(state + kStateOffsetColour));
    for (uint32_t i = 0; i < 3; ++i) store<uint32_t>(kCopiedWords + 4 * i, load<uint32_t>(state + kStateCopiedWords + 4 * i));
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04AE80, kmSetPaletteMode, game::sdk::km_set_palette_mode)
VS2_GAME_FUNCTION(0x0C04AEA0, kmSetPaletteData, game::sdk::km_set_palette_data)
VS2_GAME_FUNCTION(0x0C04ADD0, kmSetFogTable_alt, game::sdk::km_write_fog_table)
VS2_GAME_FUNCTION(0x0C04AF66, gfx_scale_float_to_int, game::sdk::gfx_scale_float_to_int)
