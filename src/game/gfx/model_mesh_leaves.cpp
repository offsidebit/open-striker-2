// Leaf routines of the hand-written model mesh drawer (gfx_mtx_push_pop_block and its command dispatch). They follow
// the drawer's register protocol rather than the C convention - the command handlers advance the command pointer in
// r4, which the dispatch loop reads back - so they are register-level rewrites that leave every register as the
// originals do (FPSCR.SZ = 0 on entry, checked).
//
// The drawing state block is at GBR (0C20E180 while a model is drawn).
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kModelScale = 0x0C20E1A8;       // float
constexpr uint32_t kVertexOut = 0x0C20E1AC;        // pointer: the transformed vertices (16 bytes each)
constexpr uint32_t kUvOut = 0x0C20E1B8;            // pointer: the texture coordinate words (8 bytes each)
constexpr uint32_t kOutEnd = 0x0C20E1BC;           // where the last leaf stopped writing
constexpr uint32_t kHalfBits = 0x3F000000;         // 0.5f
constexpr uint32_t kInverse255Bits = 0x3B808080;   // 1/255
constexpr uint32_t kLightColour = 0x0C1AC6CC;      // three floats: the light colour
constexpr uint32_t kMaterialWord = 96;             // GBR + 96: the material's two colour halfwords
constexpr uint32_t kColourOut = 0x0C20F200;        // eight floats: two RGB colours scaled by the light

float as_float(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

// The environment-mapped texture coordinates of r6 vertices (24-byte records from r4, the normal at +12): each normal
// is turned by XMTRX (w = 0), offset by the model scale and scaled by 0.5 / scale; the top halves of u and v are
// packed into one word (u high), written every `stride` bytes from `out`. The end of the output goes to 0C20E1BC.
void environment_uv(Sh4Ctx& cpu, uint32_t out, uint32_t stride, uint32_t loopHead) {
    vector_unit::require_single_moves("model environment-map leaf entered with FPSCR.SZ=1");
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    uint32_t v = cpu.r[4] + 12;
    f[7] = as_float(kHalfBits);
    f[11] = bus::load<float>(kModelScale);
    f[7] = f[7] / f[11];
    uint32_t count = cpu.r[6];
    for (;;) {
        f[0] = bus::load<float>(v);
        f[1] = bus::load<float>(v + 4);
        f[2] = bus::load<float>(v + 8);
        v += 12;
        f[3] = 0.0f;
        op_ftrv(&cpu, 0);
        f[0] = f[0] + f[11];
        f[1] = f[1] + f[11];
        f[0] = f[0] * f[7];
        f[1] = f[1] * f[7];
        cpu.r[0] = u[0] >> 16;
        cpu.fpul = u[1];
        cpu.r[1] = (cpu.r[0] << 16) | (u[1] >> 16);   // xtrct r0,r1
        bus::store<uint32_t>(out, cpu.r[1]);
        --count;
        cpu.t = count == 0;
        v += 12;
        out += stride;
        if (count == 0) break;
        loop_back_edge(loopHead);
    }
    cpu.r[1] = kOutEnd;
    cpu.r[3] = out;
    cpu.r[4] = v;
    cpu.r[6] = count;
    bus::store<uint32_t>(kOutEnd, out);
}

uint32_t low_byte(uint32_t value) { return value & 0xFF; }
float byte_float(uint32_t value) { return static_cast<float>(static_cast<int32_t>(value)); }

}  // namespace

// gfx_model_leaf_32: environment-map texture coordinates into the 8-byte records at *0C20E1B8.
void gfx_model_leaf_32(Sh4Ctx& cpu) { environment_uv(cpu, bus::load<uint32_t>(kUvOut), 8, 0x0C047572); }

// gfx_model_leaf_33_from_mtx: the same into the transformed vertices at *0C20E1AC (+12 of each 16-byte record).
void gfx_model_leaf_33_from_mtx(Sh4Ctx& cpu) {
    environment_uv(cpu, bus::load<uint32_t>(kVertexOut) + 12, 16, 0x0C0480F4);
}

// gfx_mtx_leaf_57 (command 14): the material command. After 4 bytes it holds four halfwords: the first two are
// packed into GBR + 96 (second high, first low); the bytes of all four, scaled by 1/255 and by the light colour at
// 0C1AC6CC (red, green, blue), give two colours stored at 0C20F200..0C20F20C and 0C20F214..0C20F21C (the order of
// the bytes and of the stores is the original's). r4 ends past the command.
void gfx_mtx_leaf_57(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("gfx_mtx_leaf_57 entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    auto read_halfword = [&r]() {
        const uint32_t value = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(r[4])));
        r[4] += 2;
        return value;
    };
    r[0] = 0x0C046A08;   // mova of the 1/255 constant
    r[4] += 4;
    f[7] = as_float(kInverse255Bits);
    r[5] = read_halfword();
    r[6] = read_halfword();
    f[4] = bus::load<float>(kLightColour);
    f[5] = bus::load<float>(kLightColour + 4);
    f[6] = bus::load<float>(kLightColour + 8);
    r[2] = kLightColour + 8;
    r[0] = (r[5] << 16) | (r[5] >> 16);   // swap.w
    f[4] = f[4] * f[7];
    r[0] = (r[6] << 16) | (r[0] >> 16);   // xtrct r6,r0
    f[5] = f[5] * f[7];
    bus::store<uint32_t>(cpu.gbr + kMaterialWord, r[0]);
    f[6] = f[6] * f[7];

    r[2] = low_byte(r[5]);
    r[5] >>= 8;
    f[0] = byte_float(r[2]);
    r[1] = kColourOut + 12;
    r[5] = low_byte(r[5]);
    f[1] = byte_float(r[5]);
    f[0] = f[0] * f[6];
    r[5] = read_halfword();
    r[2] = low_byte(r[6]);
    f[2] = byte_float(r[2]);
    r[6] >>= 8;
    f[1] = f[1] * f[5];
    bus::store<float>(r[1], f[0]);
    r[6] = low_byte(r[6]);
    f[0] = byte_float(r[6]);
    r[6] = read_halfword();
    r[2] = low_byte(r[5]);
    f[2] = f[2] * f[4];
    r[5] >>= 8;
    r[5] = low_byte(r[5]);
    r[1] -= 4;
    bus::store<float>(r[1], f[1]);
    f[1] = byte_float(r[2]);
    f[0] = f[0] * f[7];
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
    r[6] = low_byte(r[6]);
    f[2] = byte_float(r[5]);
    cpu.fpul = r[6];
    r[1] -= 4;
    bus::store<float>(r[1], f[0]);
    f[0] = byte_float(r[6]);
    r[1] += 28;
    f[1] = f[1] * f[6];
    f[2] = f[2] * f[5];
    f[0] = f[0] * f[4];
    bus::store<float>(r[1], f[1]);
    r[1] -= 4;
    bus::store<float>(r[1], f[2]);
    r[1] -= 4;
    bus::store<float>(r[1], f[0]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C047560, gfx_model_leaf_32, game::gfx::gfx_model_leaf_32)
VS2_GAME_FUNCTION(0x0C0480E0, gfx_model_leaf_33_from_mtx, game::gfx::gfx_model_leaf_33_from_mtx)
VS2_GAME_FUNCTION(0x0C0467E0, gfx_mtx_leaf_57, game::gfx::gfx_mtx_leaf_57)
