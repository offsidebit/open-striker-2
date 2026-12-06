// Two more pieces of the player drawing: the extra model on the second bone with its own scale pair, and the
// shadow / bone-model set drawn for one ground marker slot.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kModelDrawIndexUnit = 0x0C1145A6;   // model_draw_index_unit(index)
constexpr uint32_t kSetContext1 = 0x0C02B420;          // gfx_set_ctx_1(value)

// Offsets in the player record.
constexpr uint32_t kFlags = 28;                // word; 0x2000: drawn in this pass
constexpr uint32_t kDrawnThisPass = 0x2000;
constexpr uint32_t kBoneMatrices = 1920, kBoneMatrixBytes = 64;
constexpr uint32_t kPartScales = 1248;         // three floats per part
constexpr uint32_t kPartContext = 1512;        // one float per part, for gfx_set_ctx_1

}  // namespace

// model_draw_player_unit_ctx_compact (player, scale x, scale y): the shorter sibling of model_draw_player_unit_ctx.
// For a player drawn in this pass, the second bone matrix becomes the current matrix, its axes are scaled by the
// second part's scale triple (x and y also multiplied by the two arguments, z as it is), then it is moved by
// (0.07, 0, 0.21) in its own frame; the part's context value (+1516) goes to gfx_set_ctx_1 and model 28866 is drawn
// (a tail call). The scale triple is pushed and popped around the scaling as in the original; FPUL ends holding the
// matrix's last word from before the move.
void model_draw_player_unit_ctx_compact(uint32_t player, float scaleX, float scaleY) {
    vector_unit::require_single_moves("model_draw_player_unit_ctx_compact entered with FPSCR.SZ=1");
    constexpr uint32_t kSecondBone = 1;
    constexpr uint32_t kPartScalesSecond = kPartScales + 12;
    constexpr uint32_t kModel = 28866;
    constexpr float kOffsetX = 0x1.1eb85p-4f;   // 0.07 as the game stores it (0x3D8F5C28)
    constexpr float kOffsetZ = 0x1.ae147ap-3f;  // 0.21 (0x3E570A3D)
    static_assert(__builtin_bit_cast(uint32_t, kOffsetX) == 0x3D8F5C28u);
    static_assert(__builtin_bit_cast(uint32_t, kOffsetZ) == 0x3E570A3Du);
    {
        GuestFrame frame(20);   // r12, r13, pr and the two arguments
        store<float>(frame[0], scaleX);
        store<float>(frame[4], scaleY);
        if ((load<uint32_t>(player + kFlags) & kDrawnThisPass) == 0) return;
        vector_unit::load_matrix(player + kBoneMatrices + kBoneMatrixBytes * kSecondBone);
        const uint32_t partScale = player + kPartScalesSecond;
        const float z = load<float>(partScale + 8);
        const float x = load<float>(partScale) * load<float>(frame[0]);
        const float y = load<float>(partScale + 4) * load<float>(frame[4]);
        {
            GuestFrame pushed(12);   // the triple, pushed z first
            store<float>(pushed[8], z);
            store<float>(pushed[4], y);
            store<float>(pushed[0], x);
        }
        g_cpu.fpul = g_cpu.xf.u[15];
        vector_unit::scale_columns(x, y, z);
        vector_unit::translate(kOffsetX, 0.0f, kOffsetZ);
        call_game(kSetContext1, load<float>(player + kPartContext + 4));
    }
    tail_call_game(kModelDrawIndexUnit, kModel);
}

// model_draw_players_small_loop (player, marker, slot, x, z; context in r14): draws the shadow of one ground marker
// of the player. Skipped while the match state (context +52) is in phase 25 with its +32 below 4000, and - outside
// game mode 5 (0C29E168) - once 16 shadows (0C2C0250) are drawn this frame. camera_aim_at_point gives the distance
// zone of the point (x, z) seen from the marker (-1: too far, nothing drawn); mtx_build_ground_projection turns the
// current matrix into the projection onto the ground for that zone, which is kept as the marker's matrix (64 bytes
// per marker at 0C2854C8) and counted. The models are drawn with it by a tail call chosen by `slot`: 0 the
// ten-bone set, 1 the six-bone set, otherwise the flat ground shadow - each with the zone and the matrix.
void model_draw_players_small_loop(uint32_t player, uint32_t marker, uint32_t slot, float x, float z,
                                   ContextPointer context) {
    vector_unit::require_single_moves("model_draw_players_small_loop entered with FPSCR.SZ=1");
    constexpr uint32_t kMatchState = 52;           // context word: the match state record
    constexpr int16_t kPhaseKickOff = 25;          // the state's phase halfword (+16) value with the delay test
    constexpr int32_t kKickOffDelay = 4000;        // ... against the state's +32
    constexpr uint32_t kGameMode = 0x0C29E168;     // s8; mode 5 has no shadow limit
    constexpr int8_t kUnlimitedMode = 5;
    constexpr uint32_t kShadowCount = 0x0C2C0250;  // shadows drawn this frame
    constexpr int32_t kShadowLimit = 16;
    constexpr uint32_t kMarkerMatrices = 0x0C2854C8, kMarkerMatrixShift = 6;
    constexpr uint32_t kAimAtPoint = 0x0C0DCB08;         // camera_aim_at_point(marker, x, z) -> s8 zone, -1: far
    constexpr uint32_t kGroundProjection = 0x0C0DCC18;   // mtx_build_ground_projection(zone, x, z)
    constexpr uint32_t kDrawSet10 = 0x0C0DCFA0, kDrawSet6 = 0x0C0DCF24, kDrawGroundShadow = 0x0C0DCDC4;
    constexpr int32_t kNoZone = -1;

    uint32_t zone, matrix;
    int8_t slotByte;
    {
        GuestFrame frame(28);   // r11-r13, fr14, fr15, pr and the slot byte
        store<uint8_t>(frame[0], static_cast<uint8_t>(slot));
        const uint32_t state = load<uint32_t>(context.address + kMatchState);
        if (load<int16_t>(state + 16) == kPhaseKickOff && load<int32_t>(state + 32) < kKickOffDelay) return;
        if (load<int8_t>(kGameMode) != kUnlimitedMode && load<int32_t>(kShadowCount) >= kShadowLimit) return;
        const uint32_t result = call_game<uint32_t>(kAimAtPoint, marker, x, z);
        if (static_cast<int8_t>(result) == kNoZone) return;
        zone = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(result)));
        g_cpu.fpul = zone;   // lds r3,fpul; float FPUL,fr4
        call_game(kGroundProjection, static_cast<float>(static_cast<int32_t>(zone)), x, z);
        matrix = kMarkerMatrices + (static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(marker)))
                                    << kMarkerMatrixShift);
        vector_unit::store_matrix(matrix);
        store<int32_t>(kShadowCount, load<int32_t>(kShadowCount) + 1);
        slotByte = load<int8_t>(frame[0]);
    }
    if (slotByte == 0)
        tail_call_game(kDrawSet10, player, zone, matrix);
    else if (slotByte == 1)
        tail_call_game(kDrawSet6, player, zone, matrix);
    else
        tail_call_game(kDrawGroundShadow, player, zone, matrix);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0DCA44, model_draw_player_unit_ctx_compact, game::gfx::model_draw_player_unit_ctx_compact)
VS2_GAME_FUNCTION(0x0C0DD5A8, model_draw_players_small_loop, game::gfx::model_draw_players_small_loop)
