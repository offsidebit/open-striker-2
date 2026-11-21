// The animated billboard of a slot record: while the record's animation runs (phase byte +13 set) and the camera
// faces it, one of six frames is drawn at the record's position, turned toward the camera.
//
// Register state around the model drawer: model_draw_index_unit starts with gfx_mtx_push, which swaps the float
// banks (frchg) before storing "fr0..fr14" - those are XMTRX, not the front bank. The camera-basis code it reaches
// (gfx_mtx_transpose) works inside a bank swap too. So the drawer's only inputs are its model id and XMTRX, which
// this function builds exactly as the original does; no front-bank float register has to be handed over.
#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDrawModel = 0x0C1145A6;          // model_draw_index_unit(id)
constexpr uint32_t kFrameModels = 0x0C12EBAC;        // s16[6]: the model id of each animation frame
constexpr uint32_t kOuterBandFlag = 0x0C2E6532;      // u8: non-zero selects the outer heading band
constexpr uint32_t kCtxCamera = 0x1C;                // context word: the camera record
constexpr uint32_t kCameraEyeX = 0, kCameraEyeZ = 8, kCameraTargetX = 24, kCameraTargetZ = 32;

// The slot record.
constexpr uint32_t kSlotPosition = 0;    // x, y, z
constexpr uint32_t kSlotFrame = 12;      // u8: animation frame 0..5
constexpr uint32_t kSlotActive = 13;     // u8: non-zero while the animation runs
constexpr uint32_t kFrameCount = 6;

constexpr uint32_t kQuarterTurn = 16384, kThreeQuarterTurn = 49152, kHalfTurn = 32768;
constexpr uint32_t kSavedBytes = 12;     // r12, r13, pr

// |angle| of a sign-extended 16-bit angle, as the 16-bit value the original compares.
uint32_t angle_magnitude(int32_t angle) { return static_cast<uint32_t>(angle < 0 ? -angle : angle) & 0xFFFF; }

// Whether the billboard is drawn for the camera heading `heading`: with the flag clear when |heading| <= a quarter
// turn, with it set when |heading| >= a quarter turn. Each branch also tests three quarters of a turn, which a
// sign-extended 16-bit angle (|heading| <= half a turn) never reaches; the tests are kept in the original's order,
// re-taking the magnitude each time.
bool in_view(int32_t heading) {
    if (load<uint8_t>(kOuterBandFlag) != 0) {
        if (angle_magnitude(heading) > kThreeQuarterTurn) return false;
        return angle_magnitude(heading) >= kQuarterTurn;
    }
    if (angle_magnitude(heading) >= kThreeQuarterTurn) return true;
    return !(angle_magnitude(heading) > kQuarterTurn);
}

}  // namespace

// ai_slot_draw_billboard_frame(slot): the camera heading is the direction from the eye to the target (context
// angle routine); the billboard is rotated about y by heading + half a turn so that it faces the camera.
void slot_draw_billboard_frame(uint32_t slot, ContextPointer context) {
    if (load<uint8_t>(slot + kSlotActive) == 0) return;
    math::require_single_moves("ai_slot_draw_billboard_frame entered with FPSCR.SZ=1");
    GuestFrame frame(kSavedBytes);

    const uint32_t camera = load<uint32_t>(context.address + kCtxCamera);
    const float dz = load<float>(camera + kCameraTargetZ) - load<float>(camera + kCameraEyeZ);
    const float dx = load<float>(camera + kCameraTargetX) - load<float>(camera + kCameraEyeX);
    const int32_t heading = static_cast<int16_t>(context_angle(context, dx, dz));
    if (!in_view(heading)) return;

    // Translation to the slot position, identity rotation; the bottom row keeps the current matrix's.
    float* m = math::current_matrix();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
    m[12] = load<float>(slot + kSlotPosition);
    m[13] = load<float>(slot + kSlotPosition + 4);
    m[14] = load<float>(slot + kSlotPosition + 8);
    math::rotate_current_y(static_cast<uint32_t>(heading) + kHalfTurn);

    const uint32_t frameIndex = load<uint8_t>(slot + kSlotFrame);
    call_game(kDrawModel, static_cast<uint32_t>(load<uint16_t>(kFrameModels + 2 * frameIndex)));

    store<uint8_t>(slot + kSlotFrame, static_cast<uint8_t>(load<uint8_t>(slot + kSlotFrame) + 1));
    if (load<uint8_t>(slot + kSlotFrame) >= kFrameCount) {
        store<uint8_t>(slot + kSlotFrame, 0);
        store<uint8_t>(slot + kSlotActive, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C08F282, ai_slot_draw_billboard_frame, game::player::slot_draw_billboard_frame)
