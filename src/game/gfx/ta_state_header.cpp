// Applying a render state record (the 36-word records of render_state_defaults.cpp, packed by
// pvr_pack_polygon_header into its words +144..+160) as the current polygon header.
//
// The packed words are copied into the current state at 0C20F2A8, the vertex format is looked up from the header's
// bits, and the global parameter block the tile accelerator receives before the vertices is written to 0C18AC04:
// header, ISP/TSP, TSP and texture words, then the colours the vertex format needs. Its length goes to 0C20F388.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// The render state record.
constexpr uint32_t kPackedHeader = 144, kPackedIspTsp = 148, kPackedTsp = 152, kPackedTexture = 156;
constexpr uint32_t kPackedFlags = 160;
constexpr uint32_t kFaceColour = 112;      // 4 floats (A, R, G, B)
constexpr uint32_t kOffsetColour = 128;    // 4 floats at +128, +132, +136, +140

// The current state.
constexpr uint32_t kCurrent = 0x0C20F2A8;
enum CurrentOffset : uint32_t {
    kHeader = 0,
    kIspTsp = 16,
    kTsp = 20,
    kTexture = 24,
    kFaceColours = 32,      // 4 words, then the offset colour's 4 words at +48
    kOffsetColours = 48,
    kFlags = 64,
    kIntensityWords = 68,   // 2 words (+68, +72)
    kFaceColoursAlt = 80,   // 4 words (+80..+92)
};
constexpr uint32_t kTextureAddressMask = 0x03FFFFFF, kTextureStrideSelect = 0x20000000;
constexpr uint32_t kHeaderTextureBits = 0x7;   // header bits 24..26: 0 = no texture

constexpr uint32_t kVertexFormats = 0x0C18AC44;   // u32 vertex format per header-bit combination
constexpr uint32_t kVertexFormat = 0x0C20F318;
constexpr uint32_t kListType = 0x0C20F3F8;        // header bits 24..26
constexpr uint32_t kParameters = 0x0C18AC04;      // the global parameter block
constexpr uint32_t kParameterSummary = 0x0C20F384;   // +0 list type, +4 block length in bytes
constexpr uint32_t kListTypeMask = 0x07000000;

constexpr float kColourScale = 255.0f;   // 0x437F0000

// The index into the vertex format table: header bits 29, 24, 6, 5, 4 and 2 as one number.
uint32_t vertex_format_index(uint32_t header) {
    uint32_t index = (header & 0x20000000) >> 24;
    index |= (header & 0x01000000) >> 20;
    index |= (header & 64) >> 3;
    index |= (header & 32) >> 3;
    index |= (header & 16) >> 3;
    index |= (header & 4) >> 2;
    return index;
}

// The four floats at `source` as one packed ARGB word (each scaled by 255 and truncated, ORed in place).
uint32_t pack_colour(uint32_t source) {
    Sh4Ctx& cpu = g_cpu;
    cpu.fr.f[4] = kColourScale;
    uint32_t packed = 0;
    const uint32_t shifts[4] = {24, 16, 8, 0};
    for (uint32_t i = 0; i < 4; ++i) {
        cpu.fr.f[3] = load<float>(source + 4 * i) * cpu.fr.f[4];
        cpu.fpul = op_ftrc(cpu.fr.f[3]);
        packed |= cpu.fpul << shifts[i];
    }
    return packed;
}

// Looks up the vertex format of the current header and writes the global parameter block for it (see the top of
// the file), with its list type and length in 0C20F384.
void write_parameter_block() {
    const uint32_t header = load<uint32_t>(kCurrent + kHeader);
    store<uint32_t>(kVertexFormat, load<uint32_t>(kVertexFormats + 4 * vertex_format_index(header)));
    uint32_t out = kParameters;
    store<uint32_t>(out, load<uint32_t>(kCurrent + kHeader));
    const uint32_t listType = (load<uint32_t>(kCurrent + kHeader) & kListTypeMask) >> 24;
    store<uint32_t>(kListType, listType);
    out += 4;
    if (listType & 1) {
        // A modifier volume: the block is the header and the flags word.
        store<uint32_t>(out, load<uint32_t>(kCurrent + kFlags));
        out += 28;
    } else {
        store<uint32_t>(out, load<uint32_t>(kCurrent + kIspTsp));
        out += 4;
        store<uint32_t>(out, load<uint32_t>(kCurrent + kTsp));
        out += 4;
        store<uint32_t>(out, load<uint32_t>(kCurrent + kTexture));
        out += 4;
        auto copy_words = [&](uint32_t first, uint32_t count) {
            for (uint32_t i = 0; i < count; ++i) {
                store<uint32_t>(out, load<uint32_t>(kCurrent + first + 4 * i));
                out += 4;
            }
        };
        switch (load<uint32_t>(kVertexFormat)) {
        case 0:
            out += 16;
            break;
        case 1:   // face colour
            copy_words(kFaceColours, 4);
            break;
        case 2:   // face and offset colours, after 16 bytes of padding
            out += 16;
            copy_words(kFaceColours, 8);
            break;
        case 3:   // intensity
            copy_words(kIntensityWords, 1);
            store<uint32_t>(out, load<uint32_t>(kCurrent + kIntensityWords + 4));
            out += 12;
            break;
        case 4:   // intensity with both face colours
            copy_words(kIntensityWords, 1);
            store<uint32_t>(out, load<uint32_t>(kCurrent + kIntensityWords + 4));
            out += 12;
            copy_words(kFaceColours, 4);
            copy_words(kFaceColoursAlt, 4);
            break;
        case 16:  // packed colours
            store<uint32_t>(out, pack_colour(kCurrent + kFaceColours));
            out += 4;
            store<uint32_t>(out, pack_colour(kCurrent + kOffsetColours));
            out += 12;
            break;
        default:
            break;
        }
    }
    store<uint32_t>(kParameterSummary, load<uint32_t>(kListType));
    store<uint32_t>(kParameterSummary + 4, out - kParameters);
}

}  // namespace

// gfx_ta_state_copy_table: applies the render state record `state` (see above); returns 0. The colour words are
// copied as raw words, as the original's fmov.s pairs do (the last one is left in fr3).
uint32_t ta_state_apply(uint32_t state) {
    Sh4Ctx& cpu = g_cpu;
    GuestFrame savedRegister(4);
    store<uint32_t>(savedRegister[0], cpu.r[14]);

    store<uint32_t>(kCurrent + kHeader, load<uint32_t>(state + kPackedHeader));
    store<uint32_t>(kCurrent + kIspTsp, load<uint32_t>(state + kPackedIspTsp));
    store<uint32_t>(kCurrent + kTsp, load<uint32_t>(state + kPackedTsp));
    if (((load<uint32_t>(kCurrent + kHeader) >> 24) & kHeaderTextureBits) == 0)
        store<uint32_t>(kCurrent + kTsp,
                        (load<uint32_t>(kCurrent + kTsp) & kTextureAddressMask) | kTextureStrideSelect);
    store<uint32_t>(kCurrent + kTexture, load<uint32_t>(state + kPackedTexture));
    for (uint32_t i = 0; i < 4; ++i) {
        cpu.fr.u[3] = load<uint32_t>(state + kFaceColour + 4 * i);
        store<uint32_t>(kCurrent + kFaceColours + 4 * i, cpu.fr.u[3]);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        cpu.fr.u[3] = load<uint32_t>(state + kOffsetColour + 4 * i);
        store<uint32_t>(kCurrent + kOffsetColours + 4 * i, cpu.fr.u[3]);
    }
    store<uint32_t>(kCurrent + kFlags, load<uint32_t>(state + kPackedFlags));

    write_parameter_block();
    return 0;
}

// gfx_ta_state_copy_offsets: takes the two words at +152 / +156 of the render state record `state` as the current
// state's words +68 / +72 and its face colour (+112..+124, raw words through fr3, the last left there) as the words
// +80..+92, then writes the global parameter block for the current header as gfx_ta_state_copy_table does (no
// frame). Returns 0.
uint32_t ta_state_apply_extra_words(uint32_t state) {
    Sh4Ctx& cpu = g_cpu;
    store<uint32_t>(kCurrent + kIntensityWords, load<uint32_t>(state + kPackedTsp));
    store<uint32_t>(kCurrent + kIntensityWords + 4, load<uint32_t>(state + kPackedTexture));
    for (uint32_t i = 0; i < 4; ++i) {
        cpu.fr.u[3] = load<uint32_t>(state + kFaceColour + 4 * i);
        store<uint32_t>(kCurrent + kFaceColoursAlt + 4 * i, cpu.fr.u[3]);
    }
    write_parameter_block();
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04F1C0, gfx_ta_state_copy_table, game::gfx::ta_state_apply)
VS2_GAME_FUNCTION(0x0C04F4A0, gfx_ta_state_apply_extra_words, game::gfx::ta_state_apply_extra_words)
