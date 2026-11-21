// Start of a player's motion record (the record the player's pose matrices live in): clears the control fields,
// writes the fixed starting values, and fills the table of 22 pose matrices (+1920..+3327) with the identity matrix.
// The matrix stack is pushed around the work because the identity is built in the hardware matrix (XMTRX) first.
#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kMatrixPush = 0x0C0297D0;   // gfx_mtx_push(0): saves the current matrix on the matrix stack
constexpr uint32_t kMatrixPop = 0x0C029780;    // gfx_mtx_pop(levels): restores the matrix saved levels down

constexpr uint32_t kRecordKind = 12;           // s8: 25 selects a different start mode
constexpr uint32_t kRecordFlagsA = 8;          // word
constexpr uint32_t kRecordMode = 19;           // s8: 0 for kind 25, else 2 (copied to +20)
constexpr uint32_t kRecordModeCopy = 20;       // s8
constexpr uint32_t kRecordLimitA = 24, kRecordLimitB = 28;       // words, both start at 0x4050
constexpr uint32_t kRecordBoundA = 32, kRecordBoundB = 36;       // words, both start at -512
constexpr uint32_t kRecordWordA = 52, kRecordWordB = 56;         // words, cleared
constexpr uint32_t kRecordMarker = 80;         // s8: starts at -1
constexpr uint32_t kRecordCounter = 94;        // s8: cleared
constexpr uint32_t kRecordScaleA = 1172, kRecordScaleB = 1176;   // floats, start at 1.0
constexpr uint32_t kRecordCode = 1228;         // word: starts at 25
constexpr uint32_t kRecordVectorA = 1232, kRecordVectorB = 1236, kRecordVectorC = 1240;   // floats, cleared
constexpr uint32_t kRecordPoseMatrices = 1920; // 22 matrices of 16 floats
constexpr uint32_t kRecordPoseMatrixEnd = 3328;
constexpr uint32_t kRecordFlagB = 3772, kRecordFlagC = 3773;     // bytes, cleared
constexpr uint32_t kRecordState = 3774;        // byte: starts at 4

constexpr uint32_t kMatrixBytes = 64;
constexpr uint32_t kSavedBytes = 12 + 4;       // r11..r13 and the return address the original pushed
constexpr int32_t kLimitStart = 0x4050;
constexpr int32_t kBoundStart = -512;

}  // namespace

uint32_t pose_record_init(uint32_t record) {
    store<int8_t>(record + kRecordMarker, -1);
    store<uint8_t>(record + kRecordCounter, 0);
    store<uint32_t>(record + kRecordBoundB, static_cast<uint32_t>(kBoundStart));
    store<uint32_t>(record + kRecordBoundA, static_cast<uint32_t>(kBoundStart));
    store<uint32_t>(record + kRecordLimitB, static_cast<uint32_t>(kLimitStart));
    store<uint32_t>(record + kRecordLimitA, static_cast<uint32_t>(kLimitStart));
    store<uint8_t>(record + kRecordState, 4);
    store<uint8_t>(record + kRecordMode, load<int8_t>(record + kRecordKind) == 25 ? 0 : 2);
    store<int8_t>(record + kRecordModeCopy, load<int8_t>(record + kRecordMode));
    store<uint8_t>(record + kRecordFlagB, 0);
    store<uint8_t>(record + kRecordFlagC, 0);
    store<uint32_t>(record + kRecordWordB, 0);
    store<uint32_t>(record + kRecordWordA, 0);
    store<uint32_t>(record + kRecordFlagsA, 0);
    store<uint32_t>(record + kRecordCode, 25);
    store<float>(record + kRecordVectorC, 0.0f);
    store<float>(record + kRecordVectorB, 0.0f);
    store<float>(record + kRecordVectorA, 0.0f);
    store<float>(record + kRecordScaleB, 1.0f);
    store<float>(record + kRecordScaleA, 1.0f);

    {
        GuestFrame frame(kSavedBytes);
        g_cpu.fr.f[3] = 1.0f;
        call_game<void>(kMatrixPush, 0u);
    }

    // Build the identity in the hardware matrix (the original loaded it with paired moves) and copy it to every pose
    // slot; the matrix popped below restores the caller's own matrix. The first four float registers are left as the
    // original left them.
    gfx::vector_unit::load_identity();
    g_cpu.fr.f[0] = 1.0f;
    g_cpu.fr.f[1] = 0.0f;
    g_cpu.fr.f[2] = 0.0f;
    g_cpu.fr.f[3] = 1.0f;
    for (uint32_t slot = record + kRecordPoseMatrices; slot < record + kRecordPoseMatrixEnd; slot += kMatrixBytes) {
        gfx::vector_unit::store_matrix(slot);
    }
    return tail_call_game<uint32_t>(kMatrixPop, 1u);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DA3DC, player_pose_record_init, game::player::pose_record_init)
