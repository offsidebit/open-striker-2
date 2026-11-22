// Drawing the event ring's moving object (the ball): the model placed at the current sample with the object's
// orientation, its shadow on the ground and, in one clock mode, copies of the shadow model at the points of a
// table.
//
// Register protocol, with the original's bank switches:
//  * The model matrices are built in XMTRX (the back float bank) with pair moves and `ftrv`, and saved and
//    reloaded through bank swaps (frchg); the "fr0..fr15" of those swaps are XMTRX. The drawers and the matrix
//    stack routines read only their arguments and XMTRX (and r14, the caller's context, which is left alone).
//  * math_mtx_postmultiply returns with the banks switched: the product is XMTRX, the front bank holds the
//    multiplied matrix with fr12..fr15 put back. The original then writes the translation into the product through
//    another pair of swaps, which is a plain write of XMTRX elements 12..14 here; the FPSCR.FR flip itself stays
//    the callee's, as in the original.
//  * The original keeps its constants (the shadow scale, the minimum height, the model scale) in fr13..fr15, which
//    it saves and restores; no callee reads them, so here they are plain constants and the front registers are left
//    as the callees leave them.
#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::match {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kMatrixPush = 0x0C0297D0;      // gfx_mtx_push(matrix or 0)
constexpr uint32_t kMatrixPop = 0x0C029780;       // gfx_mtx_pop(levels)
constexpr uint32_t kMatrixCopy = 0x0C028810;      // gfx_mtx_copy16(destination, source)
constexpr uint32_t kPostMultiply = 0x0C0293C0;    // math_mtx_postmultiply(matrix): current = current * matrix
constexpr uint32_t kSetModelScale = 0x0C02B420;   // gfx_set_ctx_1(scale)
constexpr uint32_t kDrawModel = 0x0C1145A6;       // model_draw_index_unit(id)
constexpr uint32_t kDrawModelLerp = 0x0C1145A8;   // model_draw_index_lerp(id, fraction)
constexpr uint32_t kHighlightMarker = 0x0C08C834; // HUD marker drawn for a highlighted object (no arguments)
constexpr uint32_t kSecondPairMarker = 0x0C08C792;    // hud_marker_second_pair()

// The ring record.
constexpr uint32_t kOrientation = 0x58;           // 16 floats
constexpr uint32_t kCurrentSample = 14488;        // pointer: angles s16 +0/+2/+4, position x/y/z at +8
constexpr uint32_t kSampleAngleX = 0, kSampleAngleY = 2, kSampleAngleZ = 4;
constexpr uint32_t kSampleX = 8, kSampleY = 12, kSampleZ = 16;

// Context and the records it points to.
constexpr uint32_t kCtxWorld = 0x04;              // world record, mode byte at +0 (2 = no shadows)
constexpr uint32_t kCtxOptions = 0x0C;            // options record: words +64 and +100 hold the highlight bit
constexpr uint32_t kCtxClock = 0x34;              // clock record: s16 +4, s16 +10 (mode), s16 +16 (phase)
constexpr uint32_t kOptionsWordA = 64, kOptionsWordB = 100;
constexpr uint32_t kHighlightBit = 0x20;
constexpr uint32_t kClockWord4 = 4, kClockMode = 10, kClockPhase = 16;
constexpr int8_t kWorldNoShadows = 2;

// Globals.
constexpr uint32_t kAltModelWord = 0x0C2855CC;    // u32: 1 selects the alternative highlighted models
constexpr uint32_t kAltModelByte = 0x0C2E48F8;    // u8: picks between them
constexpr uint32_t kTimer = 0x0C29E19E;           // u16: compared with kTimerLimit
constexpr uint32_t kShadowPoints = 0x0C2DCEC0;    // {x, z} float pairs
constexpr uint32_t kShadowPointCount = 0x0C2DCF18;    // s32
constexpr uint32_t kTimerLimit = 1130;

constexpr uint32_t kModelHighlightA = 28610, kModelHighlightB = 28611, kModelHighlight = 25502;
constexpr uint32_t kModelBall = 29042, kModelBallAlt = 29043, kModelShadow = 28864;

constexpr float kMinHeight = 0x1.d3458cp-4f;          // 0.11408 (0x3DE9A2C6): the ball's lowest centre height
constexpr float kHighlightLift = 0x1.d3458cp-5f;      // 0.05704 (0x3D69A2C6)
constexpr float kShadowHeight = 0x1.eb851ep-7f;       // 0.015 (0x3C75C28F)
constexpr float kShadowScale = 0x1.b33332p-3f;        // 0.2125 (0x3E599999)
constexpr float kShadowScaleHighlight = 0x1.466664p-2f;   // 0.31875 (0x3EA33332)
constexpr float kHighlightScale = 0x1.899998p+0f;     // 1.5375 (0x3FC4CCCC)
constexpr float kBallScale = 0x1.066666p+0f;          // 1.025 (0x3F833333)
constexpr float kShadowFraction = 0x1.999998p-2f;      // 0.4 (0x3ECCCCCC)

// r8..r13, fr13..fr15, pr, then 148 bytes of locals: the options pointer (+0), the sample pointer (+4), the model
// translation (+8..+16), the object's orientation (+20) and its rotation part (+84).
constexpr uint32_t kFrameBytes = 40 + 148;
constexpr uint32_t kLocalOptions = 0, kLocalSample = 4, kLocalTranslation = 8;
constexpr uint32_t kLocalOrientation = 20, kLocalRotation = 84;

uint32_t sample(uint32_t ring) { return load<uint32_t>(ring + kCurrentSample); }

uint32_t sample_angle(uint32_t ring, uint32_t offset) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(sample(ring) + offset)));
}

void store_matrix_descending(uint32_t address) {
    for (int i = vu::kMatrixWords; i-- > 0;) store<uint32_t>(address + 4 * i, g_cpu.xf.u[i]);
}

// The original's inline scale: the three factors pushed below the stack pointer and popped one per column, then
// the scale handed to the drawing context. Element 15 passes through FPUL while its register takes the factors.
void scale_model(const GuestFrame& frame, float scale) {
    store<float>(frame[0] - 4, scale);
    store<float>(frame[0] - 8, scale);
    store<float>(frame[0] - 12, scale);
    g_cpu.fpul = g_cpu.xf.u[15];
    vu::scale_columns(scale, scale, scale);
    call_game(kSetModelScale, scale);
}

void draw_scaled(const GuestFrame& frame, float scale, uint32_t model) {
    scale_model(frame, scale);
    call_game(kDrawModel, model);
}

int16_t clock_word(ContextPointer context, uint32_t offset) {
    return load<int16_t>(load<uint32_t>(context.address + kCtxClock) + offset);
}

bool timer_beyond_limit() { return load<uint16_t>(kTimer) > kTimerLimit; }

// The object's matrix: Translate(sample position, lifted when highlighted) * Ry * Rz * Rx, the rotations from the
// sample's angles. The same rotation is then rebuilt as rotation part * stored orientation, and the translation put
// back into the product.
void place_object(uint32_t ring, bool highlighted, const GuestFrame& frame) {
    vu::load_identity();
    const uint32_t s = sample(ring);
    float y = load<float>(s + kSampleY);
    if (highlighted) y = y + kHighlightLift;
    vu::translate(load<float>(s + kSampleX), y, load<float>(s + kSampleZ));
    math::rotate_current_y(sample_angle(ring, kSampleAngleY));
    math::rotate_current_z(sample_angle(ring, kSampleAngleZ));
    math::rotate_current_x(sample_angle(ring, kSampleAngleX));
    for (uint32_t i = 3; i-- > 0;) store<uint32_t>(frame[kLocalTranslation + 4 * i], g_cpu.xf.u[12 + i]);

    call_game(kMatrixPush, 0u);
    vu::load_identity();
    store_matrix_descending(frame[kLocalRotation]);
    store_matrix_descending(frame[kLocalOrientation]);
    call_game(kMatrixPop, 1u);
    call_game(kMatrixCopy, frame[kLocalOrientation], ring + kOrientation);

    // The upper-left 3x3 of the popped matrix over the identity just stored, then that matrix as the current one.
    for (int column = 3; column-- > 0;)
        for (int row = 3; row-- > 0;)
            store<uint32_t>(frame[kLocalRotation + 4 * (4 * column + row)], g_cpu.xf.u[4 * column + row]);
    vu::load_matrix(frame[kLocalRotation]);
    call_game(kPostMultiply, frame[kLocalOrientation]);
    for (uint32_t i = 0; i < 3; ++i) g_cpu.xf.u[12 + i] = load<uint32_t>(frame[kLocalTranslation + 4 * i]);
}

void draw_object(ContextPointer context, bool highlighted, const GuestFrame& frame) {
    if (highlighted) {
        call_game(kHighlightMarker);
        if (load<uint32_t>(kAltModelWord) == 1) {
            if (load<uint8_t>(kAltModelByte) != 0)
                draw_scaled(frame, kHighlightScale, kModelHighlightA);
            else
                call_game(kDrawModel, kModelHighlightB);
        } else {
            draw_scaled(frame, kHighlightScale, kModelHighlight);
        }
        call_game(kSecondPairMarker);
        return;
    }
    call_game(kSecondPairMarker);
    if ((clock_word(context, kClockWord4) == 1 && timer_beyond_limit()) || clock_word(context, kClockPhase) == 15 ||
        clock_word(context, kClockPhase) == 11) {
        draw_scaled(frame, kBallScale, kModelBall);
    } else if (clock_word(context, kClockWord4) != 1) {
        draw_scaled(frame, kBallScale, kModelBallAlt);
    }
}

void draw_shadows(uint32_t ring, ContextPointer context, bool highlighted, const GuestFrame& frame) {
    vu::load_identity();
    const uint32_t s = sample(ring);
    store<uint32_t>(frame[kLocalSample], s);
    vu::translate(load<float>(s + kSampleX), kShadowHeight, load<float>(s + kSampleZ));
    scale_model(frame, highlighted ? kShadowScaleHighlight : kShadowScale);
    if (clock_word(context, kClockWord4) != 1 || timer_beyond_limit())
        call_game(kDrawModelLerp, kModelShadow, kShadowFraction);
    if (clock_word(context, kClockMode) != 3) return;
    for (int32_t i = 0; i < load<int32_t>(kShadowPointCount); ++i) {
        vu::load_identity();
        const uint32_t point = kShadowPoints + 8 * static_cast<uint32_t>(i);
        vu::translate(load<float>(point), kMinHeight, load<float>(point + 4));
        call_game(kDrawModel, kModelBall);
    }
}

}  // namespace

// match_ring_draw_object_models(ring): the object is first kept above the ground (a sample height below 0 becomes
// the minimum height). A highlight bit in the options (+64 or +100) lifts and enlarges it and selects other models.
void draw_object_models(uint32_t ring, ContextPointer context) {
    math::require_single_moves("match_ring_draw_object_models entered with FPSCR.SZ=1");
    GuestFrame frame(kFrameBytes);
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    store<uint32_t>(frame[kLocalOptions], options);
    const bool highlighted = ((load<uint32_t>(options + kOptionsWordB) | load<uint32_t>(options + kOptionsWordA)) &
                              kHighlightBit) == kHighlightBit;
    if (0.0f > load<float>(sample(ring) + kSampleY)) store<float>(sample(ring) + kSampleY, kMinHeight);

    place_object(ring, highlighted, frame);
    draw_object(context, highlighted, frame);
    if (load<int8_t>(load<uint32_t>(context.address + kCtxWorld)) == kWorldNoShadows) return;
    draw_shadows(ring, context, highlighted, frame);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C071406, match_ring_draw_object_models, game::match::draw_object_models)
