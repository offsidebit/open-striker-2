// Polygon-header and material commands of the model mesh drawer (gfx_mtx_push_pop_block): entries 2..7 and 12..14
// of its two command tables at 0C045B60 (the second, at +128, is used while 0C18A790 > 0). Like the drawer's other
// commands (model_mesh_draw.cpp, model_mesh_leaves.cpp) they are hand-written SH-4 code with a private register
// protocol - r4 = the command, returned advanced past it; r12 = the store-queue write pointer they leave; r3_bank =
// the address of the list pointer the emitters store r12 back to; GBR = the drawing state at 0C20E180 - so they are
// register-level rewrites that do the original's register moves in the original's order.
//
// Headers: point the store queues at a display list (QACR0/1 = the top byte of one of the list bases at
// *0C20F398 + 0 / 8 / 16), then write the command's four words as a TA polygon header into the list at GBR + 72 / 80
// / 88. While the model is drawn faded (0C045CC0 != 0) every list goes to the translucent one (GBR + 80) with the
// list-type and blend bits set. The "textured" forms add the texture base word at GBR + 8 to the header's fourth
// word; the first table's forms also copy the colour block at 0C20F200 after the header.
//
// Materials: the command's halfwords hold colour bytes; scaled by 1/255 (and by the light colour at 0C1AC6CC in the
// first table's forms) they become the colours at 0C20F200..0C20F21C the emitter leaves read.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kGbrTextureBase = 8;      // added to the header's fourth word by the textured forms
constexpr uint32_t kGbrMaterialWord = 96;    // the material's two colour halfwords
constexpr uint32_t kPartial = 0x0C045CC0;    // word: the model is drawn faded (translucent list)
constexpr uint32_t kFadeWord = 0x0C045CC4;   // the colours' first word while faded
constexpr uint32_t kQueueAreas = 0xFF000038; // QACR0 / QACR1
constexpr uint32_t kListSlots = 0x0C20F398;  // pointer to the list base words
constexpr uint32_t kColourBlock = 0x0C20F200;
constexpr uint32_t kBlendMode = 0x0C18A610;
constexpr uint32_t kHeaderMask = 0xFFFFFFCFu; // -49: clears bits 4 and 5 of the header's first word
constexpr uint32_t kLightColour = 0x0C1AC6CC; // three floats
constexpr uint32_t kInverse255 = 0x0C046A08;  // literal: 1/255 (0x3B808080), r0 after the `mova`
constexpr uint32_t kColourOut = 0x0C20F200;   // two RGB colours (+0..+12 and +20..+28)
constexpr uint32_t kAlphaWord = 0x0C20F220;   // the alpha byte in bits 24..31
constexpr uint32_t kAlphaFloat = 0x0C20F224;  // the alpha byte as a float

// One display list a header goes to.
struct ListTarget {
    uint32_t slot;        // offset of its base word at *0C20F398
    uint32_t gbrOffset;   // GBR offset of its write pointer
};
constexpr ListTarget kOpaque{0, 72};
constexpr ListTarget kTranslucent{8, 80};
constexpr ListTarget kPunchThrough{16, 88};
constexpr uint32_t kListWord(const ListTarget& list) { return 0x0C20E180 + list.gbrOffset; }

uint32_t read_halfword(Sh4Ctx& cpu) {
    const uint32_t value = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(cpu.r[4])));
    cpu.r[4] += 2;
    return value;
}

uint32_t low_byte(uint32_t value) { return value & 0xFF; }

// `lds rN,fpul; float fpul,frM`.
float to_float(Sh4Ctx& cpu, uint32_t value) {
    cpu.fpul = value;
    return static_cast<float>(static_cast<int32_t>(cpu.fpul));
}

float inverse_255() { return bus::load<float>(kInverse255); }

// `mov.l @r0,r1; tst r1,r1` with r0 = 0C045CC0: T = not faded.
bool not_faded(Sh4Ctx& cpu) {
    cpu.r[0] = kPartial;
    cpu.r[1] = bus::load<uint32_t>(cpu.r[0]);
    cpu.t = cpu.r[1] == 0;
    return cpu.t;
}

// QACR0 = QACR1 = the top byte of the list's base word; r0 = the base, r1 = 0xFF000038, r2 = the byte.
void point_queues(Sh4Ctx& cpu, const ListTarget& list) {
    uint32_t* const r = cpu.r;
    r[1] = kQueueAreas;
    r[0] = bus::load<uint32_t>(kListSlots);
    r[0] = bus::load<uint32_t>(r[0] + list.slot);
    r[2] = r[0] >> 24;
    bus::store<uint32_t>(r[1], r[2]);
    bus::store<uint32_t>(r[1] + 4, r[2]);
}

// The translucent forms' changes to the header: r1 |= 1 << 25 (mov #2, shll16, shll8), r3 = its low 26 bits |
// 0x001000C0 | ((~blend mode & ~3) << 24); r5 and r6 are left as the original leaves them.
void make_translucent(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[5] = 0x02000000u;
    r[1] |= r[5];
    r[2] = bus::load<uint32_t>(r[4] + 8);
    r[3] = bus::load<uint32_t>(r[4] + 12);
    r[5] = 0x03FFFFFFu;
    r[3] &= r[5];
    r[5] = 0x001000C0u;
    r[3] |= r[5];
    r[5] = bus::load<uint32_t>(kBlendMode);
    r[5] = ~r[5];
    r[6] = 0xFFFFFFFCu;   // mov #-4
    r[5] &= r[6];
    r[5] <<= 24;
    r[3] |= r[5];
}

// The end of the short headers: r3_bank = the list word, r12 = the list pointer, the four words stored, r4 += 20,
// r12 past the 32-byte block. `textured`: r5 += the texture base (r7) between the stores, as the original does.
void store_short_header(Sh4Ctx& cpu, bool textured) {
    uint32_t* const r = cpu.r;
    cpu.rbank[3] = r[12];
    r[12] = r[0];
    bus::store<uint32_t>(r[12] + 0, r[1]);
    r[4] += 20;
    bus::store<uint32_t>(r[12] + 4, r[2]);
    if (textured) r[5] += r[7];
    bus::store<uint32_t>(r[12] + 8, r[3]);
    bus::store<uint32_t>(r[12] + 12, r[5]);
    mem_pref(r[12]);
    r[12] += 32;
}

// The second table's headers (no colour block): 0C046260 (opaque), 0C046320 (translucent), 0C0462C0
// (punch-through); with `textured` 0C046640 / 0C046700 / 0C0466A0. Faded: the shared tail at 0C046380 / 0C046760.
void short_header(Sh4Ctx& cpu, const ListTarget& list, bool textured) {
    uint32_t* const r = cpu.r;
    if (not_faded(cpu)) {
        point_queues(cpu, list);
        if (textured) {
            r[0] = bus::load<uint32_t>(cpu.gbr + kGbrTextureBase);
            r[7] = r[0];
        }
        r[0] = bus::load<uint32_t>(cpu.gbr + list.gbrOffset);
        r[12] = kListWord(list);
        r[1] = bus::load<uint32_t>(r[4] + 4);
        r[5] = kHeaderMask;
        r[1] &= r[5];
        r[2] = bus::load<uint32_t>(r[4] + 8);
        r[3] = bus::load<uint32_t>(r[4] + 12);
        r[5] = bus::load<uint32_t>(r[4] + 16);
        store_short_header(cpu, textured);
        return;
    }
    // 0C046380 / 0C046760: the translucent list.
    point_queues(cpu, kTranslucent);
    if (textured) {
        r[0] = bus::load<uint32_t>(cpu.gbr + kGbrTextureBase);
        r[7] = r[0];
    }
    r[0] = bus::load<uint32_t>(cpu.gbr + kTranslucent.gbrOffset);
    r[12] = kListWord(kTranslucent);
    r[1] = bus::load<uint32_t>(r[4] + 4);
    make_translucent(cpu);
    r[5] = kHeaderMask;
    r[1] &= r[5];
    r[5] = bus::load<uint32_t>(r[4] + 16);
    store_short_header(cpu, textured);
}

// The first four words of a header with colours (r12 = 0C20F200, T = header bit 5 clear afterwards); r5 += r7
// after the first store.
void store_header_words(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    bus::store<uint32_t>(r[0] + 0, r[1]);
    r[5] += r[7];
    bus::store<uint32_t>(r[0] + 4, r[2]);
    r[2] = 32;
    bus::store<uint32_t>(r[0] + 8, r[3]);
    bus::store<uint32_t>(r[0] + 12, r[5]);
    cpu.t = (r[1] & r[2]) == 0;
}

void copy_colours(Sh4Ctx& cpu, uint32_t from, uint32_t to) {
    uint32_t* const r = cpu.r;
    r[1] = bus::load<uint32_t>(r[12] + from);
    r[2] = bus::load<uint32_t>(r[12] + from + 4);
    r[3] = bus::load<uint32_t>(r[12] + from + 8);
    r[5] = bus::load<uint32_t>(r[12] + from + 12);
    bus::store<uint32_t>(r[0] + to, r[1]);
    bus::store<uint32_t>(r[0] + to + 4, r[2]);
    bus::store<uint32_t>(r[0] + to + 8, r[3]);
    bus::store<uint32_t>(r[0] + to + 12, r[5]);
}

void finish_header(Sh4Ctx& cpu, uint32_t listWord) {
    uint32_t* const r = cpu.r;
    r[4] += 20;
    r[12] = r[0];
    r[2] = listWord;
    cpu.rbank[3] = r[2];
    r[12] += 32;
}

// 0C046500: the faded form of the first table's textured headers (gfx_mtx_leaf_112's faded form plus the texture
// base): with header bit 5 a second block of the two colour sets, their first words replaced by the fade word.
void faded_textured_header(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    point_queues(cpu, kTranslucent);
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrTextureBase);
    r[7] = r[0];
    r[0] = bus::load<uint32_t>(cpu.gbr + kTranslucent.gbrOffset);
    r[1] = bus::load<uint32_t>(r[4] + 4);
    make_translucent(cpu);
    r[12] = kColourBlock;
    r[5] = bus::load<uint32_t>(r[4] + 16);
    store_header_words(cpu);
    mem_pref(r[0]);
    if (!cpu.t) {
        r[1] = kFadeWord;
        r[6] = bus::load<uint32_t>(r[1]);
        r[0] += 32;
        r[2] = bus::load<uint32_t>(r[12] + 4);
        r[3] = bus::load<uint32_t>(r[12] + 8);
        r[5] = bus::load<uint32_t>(r[12] + 12);
        bus::store<uint32_t>(r[0] + 0, r[6]);
        bus::store<uint32_t>(r[0] + 4, r[2]);
        bus::store<uint32_t>(r[0] + 8, r[3]);
        bus::store<uint32_t>(r[0] + 12, r[5]);
        r[2] = bus::load<uint32_t>(r[12] + 20);
        r[3] = bus::load<uint32_t>(r[12] + 24);
        r[5] = bus::load<uint32_t>(r[12] + 28);
        bus::store<uint32_t>(r[0] + 16, r[6]);
        bus::store<uint32_t>(r[0] + 20, r[2]);
        bus::store<uint32_t>(r[0] + 24, r[3]);
        bus::store<uint32_t>(r[0] + 28, r[5]);
        mem_pref(r[0]);
    }
    finish_header(cpu, kListWord(kTranslucent));
}

// The textured header and the first colour set's start in its own upper half, as gfx_mtx_leaf_112 (0C046400).
void textured_header_opaque(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    if (!not_faded(cpu)) return faded_textured_header(cpu);
    point_queues(cpu, kOpaque);
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrTextureBase);
    r[7] = r[0];
    r[0] = bus::load<uint32_t>(cpu.gbr + kOpaque.gbrOffset);
    r[1] = bus::load<uint32_t>(r[4] + 4);
    r[2] = bus::load<uint32_t>(r[4] + 8);
    r[3] = bus::load<uint32_t>(r[4] + 12);
    r[5] = bus::load<uint32_t>(r[4] + 16);
    r[12] = kColourBlock;
    store_header_words(cpu);
    r[1] = bus::load<uint32_t>(r[12] + 0);
    r[2] = bus::load<uint32_t>(r[12] + 4);
    r[3] = bus::load<uint32_t>(r[12] + 8);
    r[5] = bus::load<uint32_t>(r[12] + 12);
    if (!cpu.t) {
        mem_pref(r[0]);
        r[0] += 32;
        bus::store<uint32_t>(r[0] + 0, r[1]);
        bus::store<uint32_t>(r[0] + 4, r[2]);
        bus::store<uint32_t>(r[0] + 8, r[3]);
        bus::store<uint32_t>(r[0] + 12, r[5]);
        r[1] = bus::load<uint32_t>(r[12] + 16);
        r[2] = bus::load<uint32_t>(r[12] + 20);
        r[3] = bus::load<uint32_t>(r[12] + 24);
        r[5] = bus::load<uint32_t>(r[12] + 28);
    }
    bus::store<uint32_t>(r[0] + 16, r[1]);
    bus::store<uint32_t>(r[0] + 20, r[2]);
    bus::store<uint32_t>(r[0] + 24, r[3]);
    bus::store<uint32_t>(r[0] + 28, r[5]);
    mem_pref(r[0]);
    finish_header(cpu, kListWord(kOpaque));
}

// 0C046480 / 0C0465C0: the header alone in its block; with bit 5 the two colour sets in a second block.
void textured_header_other(Sh4Ctx& cpu, const ListTarget& list) {
    uint32_t* const r = cpu.r;
    if (!not_faded(cpu)) return faded_textured_header(cpu);
    point_queues(cpu, list);
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrTextureBase);
    r[7] = r[0];
    r[0] = bus::load<uint32_t>(cpu.gbr + list.gbrOffset);
    r[1] = bus::load<uint32_t>(r[4] + 4);
    r[2] = bus::load<uint32_t>(r[4] + 8);
    r[3] = bus::load<uint32_t>(r[4] + 12);
    r[12] = kColourBlock;
    r[5] = bus::load<uint32_t>(r[4] + 16);
    store_header_words(cpu);
    mem_pref(r[0]);
    if (!cpu.t) {
        r[0] += 32;
        copy_colours(cpu, 0, 0);
        copy_colours(cpu, 16, 16);
        mem_pref(r[0]);
    }
    finish_header(cpu, kListWord(list));
}

}  // namespace

// Second table, entries 2..4: headers without colours.
void mesh_header_opaque(Sh4Ctx& cpu) { short_header(cpu, kOpaque, false); }
void mesh_header_translucent(Sh4Ctx& cpu) { short_header(cpu, kTranslucent, false); }
void mesh_header_punch_through(Sh4Ctx& cpu) { short_header(cpu, kPunchThrough, false); }
// Second table, entries 5..7: the same with the texture base added.
void mesh_header_textured_opaque(Sh4Ctx& cpu) { short_header(cpu, kOpaque, true); }
void mesh_header_textured_translucent(Sh4Ctx& cpu) { short_header(cpu, kTranslucent, true); }
void mesh_header_textured_punch_through(Sh4Ctx& cpu) { short_header(cpu, kPunchThrough, true); }
// First table, entries 5..7: textured headers with the colour block.
void mesh_header_coloured_opaque(Sh4Ctx& cpu) { textured_header_opaque(cpu); }
void mesh_header_coloured_translucent(Sh4Ctx& cpu) { textured_header_other(cpu, kTranslucent); }
void mesh_header_coloured_punch_through(Sh4Ctx& cpu) { textured_header_other(cpu, kPunchThrough); }

// gfx_mtx_leaf_38 (first table, entry 12): the light colour scaled by 1/255 (fr4..fr6); the command's first two
// halfwords packed into GBR + 96; bytes 0, 1, 2 of them times blue, green, blue into 0C20F20C, 08, 04 and byte 3 times
// 1/255 into 0C20F200.
void mesh_material_lit(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("mesh material command entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[2] = kLightColour;
    r[0] = kInverse255;
    r[4] += 4;
    f[7] = inverse_255();
    r[5] = read_halfword(cpu);
    r[6] = read_halfword(cpu);
    f[4] = bus::load<float>(r[2]);
    r[2] += 4;
    f[5] = bus::load<float>(r[2]);
    r[2] += 4;
    f[6] = bus::load<float>(r[2]);
    r[0] = (r[5] << 16) | (r[5] >> 16);   // swap.w r5,r0
    f[4] = f[4] * f[7];
    r[0] = (r[6] << 16) | (r[0] >> 16);   // xtrct r6,r0
    f[5] = f[5] * f[7];
    bus::store<uint32_t>(cpu.gbr + kGbrMaterialWord, r[0]);
    f[6] = f[6] * f[7];
    r[1] = kColourOut + 12;
    r[2] = low_byte(r[5]);
    r[5] >>= 8;
    f[0] = to_float(cpu, r[2]);
    r[5] = low_byte(r[5]);
    r[2] = low_byte(r[6]);
    f[1] = to_float(cpu, r[5]);
    f[0] = f[0] * f[6];
    f[2] = to_float(cpu, r[2]);
    r[6] >>= 8;
    f[1] = f[1] * f[5];
    r[6] = low_byte(r[6]);
    bus::store<float>(r[1], f[0]);
    f[2] = f[2] * f[6];
    f[0] = to_float(cpu, r[6]);
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    f[0] = f[0] * f[7];
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
    r[1] -= 4;
    bus::store<float>(r[1], f[0]);
}

// gfx_mtx_leaf_29 (first table, entry 13): bytes 0, 1, 2 of the command's two halfwords times the light colour's
// blue, green, red (scaled by 1/255) into 0C20F21C, 18, 14.
void mesh_material_lit_second(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("mesh material command entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[2] = kLightColour;
    r[0] = kInverse255;
    r[4] += 4;
    f[7] = inverse_255();
    r[1] = kColourOut + 28;
    f[4] = bus::load<float>(r[2]);
    r[2] += 4;
    f[5] = bus::load<float>(r[2]);
    r[2] += 4;
    f[6] = bus::load<float>(r[2]);
    r[5] = read_halfword(cpu);
    f[4] = f[4] * f[7];
    r[6] = read_halfword(cpu);
    f[5] = f[5] * f[7];
    r[2] = low_byte(r[5]);
    f[6] = f[6] * f[7];
    f[0] = to_float(cpu, r[2]);
    r[5] >>= 8;
    r[5] = low_byte(r[5]);
    f[0] = f[0] * f[6];
    f[1] = to_float(cpu, r[5]);
    r[6] = low_byte(r[6]);
    f[2] = to_float(cpu, r[6]);
    f[1] = f[1] * f[5];
    bus::store<float>(r[1], f[0]);
    f[2] = f[2] * f[4];
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
}

// gfx_mtx_leaf_31 (second table, entry 12): the first halfword twice into GBR + 96; its bytes and the second's low
// byte, then the second's high byte, times 1/255 into 0C20F20C, 08, 04, 00 (fr4 = the last).
void mesh_material_plain(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("mesh material command entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[4] += 4;
    r[5] = read_halfword(cpu);
    r[6] = read_halfword(cpu);
    r[0] = (r[5] << 16) | (r[5] >> 16);   // swap.w r5,r0
    r[0] = (r[5] << 16) | (r[0] >> 16);   // xtrct r5,r0 (the original's: the first halfword in both halves)
    r[2] = low_byte(r[5]);
    bus::store<uint32_t>(cpu.gbr + kGbrMaterialWord, r[0]);
    r[0] = kInverse255;
    r[5] >>= 8;
    r[5] = low_byte(r[5]);
    f[7] = inverse_255();
    f[0] = to_float(cpu, r[2]);
    r[2] = low_byte(r[6]);
    f[1] = to_float(cpu, r[5]);
    f[0] = f[0] * f[7];
    r[1] = kColourOut + 12;
    r[6] >>= 8;
    f[2] = to_float(cpu, r[2]);
    r[6] = low_byte(r[6]);
    f[1] = f[1] * f[7];
    f[4] = to_float(cpu, r[6]);
    f[2] = f[2] * f[7];
    bus::store<float>(r[1], f[0]);
    f[4] = f[4] * f[7];
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
    r[1] -= 4;
    bus::store<float>(r[1], f[4]);
}

// gfx_mtx_leaf_22 (second table, entry 13): bytes 0, 1 of the first halfword and byte 0 of the second times 1/255
// into 0C20F21C, 18, 14.
void mesh_material_plain_second(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("mesh material command entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[4] += 4;
    r[5] = read_halfword(cpu);
    r[0] = kInverse255;
    r[6] = read_halfword(cpu);
    f[7] = inverse_255();
    r[2] = low_byte(r[5]);
    r[1] = kColourOut + 28;
    r[5] >>= 8;
    f[0] = to_float(cpu, r[2]);
    r[5] = low_byte(r[5]);
    f[1] = to_float(cpu, r[5]);
    r[6] = low_byte(r[6]);
    f[2] = to_float(cpu, r[6]);
    f[0] = f[0] * f[7];
    f[1] = f[1] * f[7];
    f[2] = f[2] * f[7];
    bus::store<float>(r[1], f[0]);
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
}

// gfx_mtx_leaf_56 (second table, entry 14): four halfwords. The first two are packed into GBR + 96 and their bytes
// (times 1/255) are the first colour (0C20F20C..00, the fourth byte as the alpha) - the fourth byte also goes to
// 0C20F220 (in bits 24..31) and unscaled to 0C20F224; the low bytes of the last two, and the third's high byte,
// times 1/255 are the second colour at 0C20F21C, 18, 14.
void mesh_material_alpha(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("mesh material command entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[4] += 4;
    r[5] = read_halfword(cpu);
    r[0] = kInverse255;
    r[6] = read_halfword(cpu);
    f[7] = inverse_255();
    r[0] = (r[5] << 16) | (r[5] >> 16);   // swap.w r5,r0
    r[0] = (r[6] << 16) | (r[0] >> 16);   // xtrct r6,r0
    r[2] = low_byte(r[5]);
    bus::store<uint32_t>(cpu.gbr + kGbrMaterialWord, r[0]);
    r[5] >>= 8;
    cpu.fpul = r[2];
    r[5] = low_byte(r[5]);
    r[1] = kColourOut + 12;
    f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    r[2] = low_byte(r[6]);
    cpu.fpul = r[5];
    r[6] >>= 8;
    f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    cpu.fpul = r[2];
    r[6] = low_byte(r[6]);
    f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    r[5] = read_halfword(cpu);
    f[0] = f[0] * f[7];
    f[4] = to_float(cpu, r[6]);
    r[0] = kAlphaWord;
    r[6] <<= 24;
    bus::store<uint32_t>(r[0], r[6]);
    r[0] = kAlphaFloat;
    bus::store<float>(r[0], f[4]);
    r[6] = read_halfword(cpu);
    f[1] = f[1] * f[7];
    r[2] = low_byte(r[5]);
    f[2] = f[2] * f[7];
    cpu.fpul = r[2];
    f[4] = f[4] * f[7];
    bus::store<float>(r[1], f[0]);
    f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    r[5] >>= 8;
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    r[5] = low_byte(r[5]);
    cpu.fpul = r[5];
    r[6] = low_byte(r[6]);
    f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
    cpu.fpul = r[6];
    r[1] -= 4;
    bus::store<float>(r[1], f[4]);
    f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    r[1] += 28;
    f[0] = f[0] * f[7];
    f[1] = f[1] * f[7];
    f[2] = f[2] * f[7];
    bus::store<float>(r[1], f[0]);
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C046260, gfx_mtx_leaf_73, game::gfx::mesh_header_opaque)
VS2_GAME_FUNCTION(0x0C046320, gfx_mtx_leaf_72_same_shape, game::gfx::mesh_header_translucent)
VS2_GAME_FUNCTION(0x0C0462C0, gfx_mtx_leaf_72, game::gfx::mesh_header_punch_through)
VS2_GAME_FUNCTION(0x0C046640, gfx_mtx_leaf_79, game::gfx::mesh_header_textured_opaque)
VS2_GAME_FUNCTION(0x0C046700, gfx_mtx_leaf_78_same_shape, game::gfx::mesh_header_textured_translucent)
VS2_GAME_FUNCTION(0x0C0466A0, gfx_mtx_leaf_78, game::gfx::mesh_header_textured_punch_through)
VS2_GAME_FUNCTION(0x0C046400, gfx_mtx_leaf_118, game::gfx::mesh_header_coloured_opaque)
VS2_GAME_FUNCTION(0x0C046480, gfx_mtx_leaf_118_same_shape, game::gfx::mesh_header_coloured_translucent)
VS2_GAME_FUNCTION(0x0C0465C0, gfx_mtx_leaf_118_ff000038, game::gfx::mesh_header_coloured_punch_through)
VS2_GAME_FUNCTION(0x0C046860, gfx_mtx_leaf_38, game::gfx::mesh_material_lit)
VS2_GAME_FUNCTION(0x0C0468C0, gfx_mtx_leaf_29, game::gfx::mesh_material_lit_second)
VS2_GAME_FUNCTION(0x0C046900, gfx_mtx_leaf_31, game::gfx::mesh_material_plain)
VS2_GAME_FUNCTION(0x0C046940, gfx_mtx_leaf_22, game::gfx::mesh_material_plain_second)
VS2_GAME_FUNCTION(0x0C046980, gfx_mtx_leaf_56, game::gfx::mesh_material_alpha)
