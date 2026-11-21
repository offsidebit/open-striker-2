// The role marker drawn on a player (from match_players_frame_update): a model placed in the player's body frame,
// offset and enlarged by the player's three extents, spun by a smoothed speed.
//
// Register protocol: the original builds the marker matrix in XMTRX (the back bank) through bank swaps and pair
// moves, keeps its intermediate values in fr12..fr15 (saved and restored before its tail jump) and hands only the
// model id (r4) to model_draw_index_unit and the scale (fr4) to gfx_set_ctx_1. The drawer's apparent float inputs
// (gfx_mtx_push and the camera-basis transpose) are XMTRX elements read inside bank swaps, so nothing else has to
// be written into the front bank. MACL is saved and restored around its multiplications, as here.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::player {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kSetModelScale = 0x0C02B420;   // gfx_set_ctx_1(scale)
constexpr uint32_t kDrawModel = 0x0C1145A6;       // model_draw_index_unit(id)

// Player record.
constexpr uint32_t kPlayerFlags = 28;             // word
constexpr uint32_t kPlayerDrawable = 0x2000;      // flag: the marker is drawn
constexpr uint32_t kPlayerMarkerLevel = 20;       // s8: no marker above 2
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;            // floats: position
constexpr uint32_t kPlayerFromX = 1148, kPlayerFromZ = 1156;    // floats: the point the movement is measured from
constexpr uint32_t kPlayerExtents = 1260;         // three floats (x, y, z)
constexpr uint32_t kPlayerModelScale = 1516;      // float
constexpr uint32_t kPlayerBodyMatrix = 1920 + 64;    // 16 floats
constexpr int8_t kMaxMarkerLevel = 2;

// Globals.
constexpr uint32_t kMarkerSpins = 0x0C2C0324;     // per marker index: u16 speed, u16 smoothed (the spin angle)
constexpr uint32_t kSpinDisable = 0x0C2E46F7;     // u8: low 5 bits above 16 stop the speed measure
constexpr uint32_t kFrameRate = 0x0C29E120;       // s32: frame rate scale
constexpr uint32_t kSpinDisableMask = 0x1F, kSpinDisableAbove = 16;
constexpr uint32_t kSmoothingWeight = 1792;
constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // game value 9.99999941e-08
constexpr float kSpeedScale = 60000.0f;

// r12, r13, fr12..fr15, pr, MACL, then the locals: z offset (+0), x offset (+4), model id (+8), y extent (+12).
constexpr uint32_t kSavedBytes = 32, kLocalBytes = 16;
constexpr uint32_t kLocalZ = 0, kLocalX = 4, kLocalModel = 8, kLocalExtentY = 12;

// The marker's speed word: the distance moved this frame, in 1/60000, or 0 while the spin is disabled.
void measure_speed(uint32_t player, uint32_t spin) {
    if ((load<uint8_t>(kSpinDisable) & kSpinDisableMask) > kSpinDisableAbove) {
        store<uint16_t>(spin, 0);
        return;
    }
    const float dx = load<float>(player + kPlayerX) - load<float>(player + kPlayerFromX);
    const float dz = load<float>(player + kPlayerZ) - load<float>(player + kPlayerFromZ);
    const float distanceSquared = dx * dx + dz * dz;
    const float distance = kMinDistanceSquared > distanceSquared ? 0.0f : std::sqrt(distanceSquared);
    store<uint16_t>(spin, static_cast<uint16_t>(op_ftrc(distance * kSpeedScale)));
}

// The smoothed word moves toward the speed word: (1792 * smoothed + rate * speed) / (rate + 1792).
uint32_t smooth_spin(uint32_t spin) {
    const uint32_t weighted = multiply_u16(kSmoothingWeight, static_cast<uint32_t>(load<int16_t>(spin + 2)));
    const uint32_t rate = load<uint32_t>(kFrameRate);
    const uint32_t current = multiply_32(rate, load<uint16_t>(spin));
    return game_udiv(weighted + current, rate + kSmoothingWeight);
}

// Everything before the tail jump to the drawer; false when no marker is drawn.
bool place_marker(uint32_t player, uint32_t model, uint32_t index, float offsetX, float offsetZ, float growth) {
    SavedMacl savedMacl;
    GuestFrame frame(kSavedBytes + kLocalBytes);
    store<uint16_t>(frame[kLocalModel], static_cast<uint16_t>(model));
    store<float>(frame[kLocalX], offsetX);
    store<float>(frame[kLocalZ], offsetZ);
    if ((load<uint32_t>(player + kPlayerFlags) & kPlayerDrawable) == 0) return false;
    if (load<int8_t>(player + kPlayerMarkerLevel) > kMaxMarkerLevel) return false;

    vu::load_matrix(player + kPlayerBodyMatrix);
    const float extentX = load<float>(player + kPlayerExtents);
    const float extentY = load<float>(player + kPlayerExtents + 4);
    store<float>(frame[kLocalExtentY], extentY);
    const float extentZ = load<float>(player + kPlayerExtents + 8);
    const float modelScale = load<float>(player + kPlayerModelScale);
    const float x = load<float>(frame[kLocalX]) * extentX;
    store<float>(frame[kLocalX], x);
    const float z = load<float>(frame[kLocalZ]) * extentZ;
    store<float>(frame[kLocalZ], z);
    vu::translate(x, 0.0f, z);

    const uint32_t spin = kMarkerSpins + 4 * index;
    measure_speed(player, spin);
    store<uint16_t>(spin + 2, static_cast<uint16_t>(smooth_spin(spin)));

    // The scale: growth plus each extent, pushed below the stack pointer and popped one per column; matrix element
    // 15 waits in FPUL meanwhile.
    const float sx = growth + extentX, sy = growth + load<float>(frame[kLocalExtentY]), sz = growth + extentZ;
    store<float>(frame[0] - 4, sz);
    store<float>(frame[0] - 8, sy);
    store<float>(frame[0] - 12, sx);
    g_cpu.fpul = g_cpu.xf.u[15];
    vu::scale_columns(sx, sy, sz);
    math::rotate_current_y(load<uint16_t>(spin + 2));
    call_game(kSetModelScale, modelScale);
    return true;
}

}  // namespace

// player_draw_role_marker(player, model, index, offset x, (unused), offset z, growth): `index` selects the
// marker's spin words; the offsets are fractions of the player's x and z extents.
void draw_role_marker(uint32_t player, uint32_t model, uint32_t index, float offsetX, float /*unused*/, float offsetZ,
                      float growth) {
    math::require_single_moves("player_draw_role_marker entered with FPSCR.SZ=1");
    if (!place_marker(player, model, index, offsetX, offsetZ, growth)) return;
    // The original pops its frame (MACL included) and jumps to the drawer with the model id it stored as a halfword.
    tail_call_game(kDrawModel, static_cast<uint32_t>(model & 0xFFFF));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DC740, player_draw_role_marker, game::player::draw_role_marker)
