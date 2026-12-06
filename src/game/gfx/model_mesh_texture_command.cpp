// Command 10 of the model mesh drawer's two command tables (0C045B60 / +128, gfx_mtx_push_pop_block in
// model_mesh_draw.cpp): selects the texture the next headers use. Its halfword at +6 is a texture number relative to
// the drawing state's base (GBR + 2); the table at GBR + 24 has an 8-byte entry per texture whose first halfword,
// shifted to bits 21.., becomes the texture base word at GBR + 8 that the textured header commands
// (model_mesh_commands.cpp) add to the header's texture word.
//
// Register protocol of the drawer's commands (hand-written): r4 = the command, returned advanced past it (8 bytes);
// GBR = the drawing state (0C20E180). Register-level: r0, r1, r2 and r4 end as the original leaves them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kGbrTextureFirst = 2;     // halfword: added to the command's texture number
constexpr uint32_t kGbrTextureBase = 8;      // word: the texture base the header commands add
constexpr uint32_t kGbrTextureTable = 24;    // pointer: 8 bytes per texture, the first halfword used
constexpr uint32_t kTextureShift = 21;

uint32_t load_s16(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

}  // namespace

// 0C03CC96
void mesh_select_texture(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = load_s16(cpu.gbr + kGbrTextureFirst);
    r[4] += 6;
    r[1] = load_s16(r[4]);
    r[4] += 2;
    r[2] = kTextureShift;
    r[1] += r[0];
    r[0] = load<uint32_t>(cpu.gbr + kGbrTextureTable);
    r[1] += r[1];
    r[1] <<= 2;
    r[0] = load_s16(r[0] + r[1]);
    r[0] <<= kTextureShift;   // shld r2,r0 with r2 = 21
    store<uint32_t>(cpu.gbr + kGbrTextureBase, r[0]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03CC96, mesh_command_select_texture, game::gfx::mesh_select_texture)
