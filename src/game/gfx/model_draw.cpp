// Drawing a model by its index in the model table, and the small draw-state helpers around it.
//
// A model table entry (a pointer, valid when greater than zero) holds a flag word at +4: bit 0 selects the drawing
// path for models that are drawn as a whole, bit 1 says the camera basis is already up to date.
#include "abi.h"
#include "gfx/records.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kModelTablePointer = 0x0C362244;   // pointer to the table of model entry pointers
constexpr uint32_t kModelCount = 29066;               // indices at or above this are ignored
constexpr uint32_t kFlagWholeDraw = 0x1;
constexpr uint32_t kFlagBasisValid = 0x2;
constexpr uint32_t kModelMatrix = 0x0C361FBC;         // matrix the model is drawn relative to
constexpr uint32_t kCameraBasisMatrix = 0x0C1AD5D0;   // matrix loaded for the draw setup

// Library routines called from here.
constexpr uint32_t kMatrixPush = 0x0C0297D0;
constexpr uint32_t kMatrixPop = 0x0C029780;
constexpr uint32_t kMatrixMultiply = 0x0C0294A0;
constexpr uint32_t kCameraBasisUpdate = 0x0C02BB10;
constexpr uint32_t kMultiplyCurrentPaired = 0x0C029460;  // current = matrix * current (math_mtx_multiply_paired)
constexpr uint32_t kDrawBodyA = 0x0C02BC30;
constexpr uint32_t kDrawBodyB = 0x0C02BCA0;
constexpr uint32_t kDrawSetupA = 0x0C02B5C0;
constexpr uint32_t kDrawSetupB = 0x0C02B620;
constexpr uint32_t kPrepareScene = 0x0C028420;
constexpr uint32_t kDrawWholeA = 0x0C0459E0;
constexpr uint32_t kDrawWholeB = 0x0C0459A0;
constexpr uint32_t kDrawSubmit = 0x0C02BDF0;

// Entry for `index`, or 0 when the index is out of range or the entry is not a valid pointer.
uint32_t model_entry(uint32_t index) {
    if (index >= kModelCount) return 0;
    const uint32_t entry = load<uint32_t>(load<uint32_t>(kModelTablePointer) + index * 4);
    return static_cast<int32_t>(entry) > 0 ? entry : 0;
}

// Draws entry `index` between a matrix push and a pop; `fraction` below 1 selects the partial variants.
// `relativeToModelMatrix` multiplies the model matrix in first.
void draw_model(uint32_t index, float fraction, bool relativeToModelMatrix) {
    const uint32_t entry = model_entry(index);
    if (entry == 0) return;
    call_game(kMatrixPush, 0);
    if (relativeToModelMatrix) call_game(kMatrixMultiply, kModelMatrix);
    const bool partial = 1.0f > fraction;
    if (ModelEntry(entry).flags() & kFlagWholeDraw) {
        if (partial)
            call_game(kDrawSetupB, entry, fraction);
        else
            call_game(kDrawSetupA, entry);
    } else {
        call_game(kPrepareScene);
        if (partial)
            call_game(kDrawWholeB, entry, fraction);
        else
            call_game(kDrawWholeA, entry);
    }
    call_game(kMatrixPop, 1);
}

}  // namespace

// Draws model `index` at full size.
void model_draw_index_unit(uint32_t index) { draw_model(index, 1.0f, true); }

// Draws model `index`; a fraction below 1 uses the partial path.
void model_draw_index_lerp(uint32_t index, float fraction) { draw_model(index, fraction, true); }

// Same as the two above without composing the model matrix first.
void model_draw_index_fast(uint32_t index) { draw_model(index, 1.0f, false); }
void model_draw_index_lerp_fast(uint32_t index, float fraction) { draw_model(index, fraction, false); }

// Draws model `index` through the submit path when its whole-draw flag is set.
void model_draw_index(uint32_t index) {
    const uint32_t entry = model_entry(index);
    if (entry == 0) return;
    {
        GuestFrame frame(8);  // saved r13 and pr
        call_game(kMatrixPush, 0);
        call_game(kMatrixMultiply, kModelMatrix);
        if (ModelEntry(entry).flags() & kFlagWholeDraw) call_game(kDrawSubmit, entry);
    }
    tail_call_game(kMatrixPop, 1);
}

// Draws model `index` with the model matrix (0C361FBC) as the current matrix: pushes the current matrix, loads the
// model matrix into XMTRX in its place (not multiplied in), draws through the setup path for whole-drawn models or
// the direct path otherwise (without the scene preparation draw_model does), and pops; a fraction below 1 selects
// the partial variants.
void model_draw_index_saved_mtx_lerp(uint32_t index, float fraction) {
    vector_unit::require_single_moves("model_draw_index_saved_mtx entered with FPSCR.SZ=1");
    const uint32_t entry = model_entry(index);
    if (entry == 0) return;
    {
        GuestFrame frame(12);   // r13, fr15 and pr
        call_game(kMatrixPush, 0);
        vector_unit::load_matrix(kModelMatrix);
        const bool partial = 1.0f > fraction;
        if (ModelEntry(entry).flags() & kFlagWholeDraw) {
            if (partial)
                call_game(kDrawSetupB, entry, fraction);
            else
                call_game(kDrawSetupA, entry);
        } else {
            if (partial)
                call_game(kDrawWholeB, entry, fraction);
            else
                call_game(kDrawWholeA, entry);
        }
    }
    tail_call_game(kMatrixPop, 1);
}

// The same at full size: the original sets the fraction to 1 and runs into the routine above.
void model_draw_index_saved_mtx(uint32_t index) { model_draw_index_saved_mtx_lerp(index, 1.0f); }

// Rebuilds the camera basis if the entry asks for it, pushes the matrix, loads the basis registers and continues
// into the draw body.
void model_begin_draw(uint32_t entry) {
    {
        GuestFrame frame(8);  // pr and the pushed entry
        store<uint32_t>(frame[0], entry);
        if (!(ModelEntry(entry).flags() & kFlagBasisValid)) call_game(kCameraBasisUpdate);
        call_game(kMatrixPush, 0);
        call_game(kMultiplyCurrentPaired, kCameraBasisMatrix);
    }
    tail_call_game(kDrawBodyA, entry);
}

// Same with a fraction for the draw body.
void model_begin_draw_fraction(uint32_t entry, float fraction) {
    {
        GuestFrame frame(12);  // pr and two local words: the entry and the fraction
        store<uint32_t>(frame[0], entry);
        store<float>(frame[4], fraction);
        if (!(ModelEntry(entry).flags() & kFlagBasisValid)) call_game(kCameraBasisUpdate);
        call_game(kMatrixPush, 0);
        call_game(kMultiplyCurrentPaired, kCameraBasisMatrix);
    }
    tail_call_game(kDrawBodyB, entry, fraction);
}

// Pushes the matrix and runs the register-load pass over the camera basis matrix.
void model_push_and_load_basis() {
    {
        GuestFrame frame(4);  // pr
        call_game(kMatrixPush, 0);
    }
    tail_call_game(kMultiplyCurrentPaired, kCameraBasisMatrix);
}

// Draws an entry's primitives through the vertex emitter. Entries whose first word is negative or whose attribute
// word (+24) is zero are skipped; otherwise a 12-byte parameter block is built and passed along.
void gfx_draw_submit(uint32_t entry) {
    constexpr uint32_t kStoreQueueA = 0xFF000038, kStoreQueueB = 0xFF00003C;   // store-queue address registers
    constexpr uint32_t kStoreQueueValue = 12;
    constexpr uint32_t kBaseFlags = 0x0C1BED74;       // word merged into the entry's attribute word
    constexpr uint32_t kAttributeMask = 0x00030000, kAttributeAdd = 0x818C0000;
    constexpr uint32_t kBlock = 0x0C1BED08;           // parameter block {attributes, 0, source word}
    constexpr uint32_t kSourceA = 0x0C1B16D0, kSourceB = 0x0C1B16D4;
    constexpr uint32_t kEmitVertices = 0x0C03B860;
    constexpr uint32_t kNoSecondary = 0xFFFFFFFF;

    {
        GuestFrame frame(8);  // pr and the pushed entry
        store<uint32_t>(frame[0], entry);
        model_push_and_load_basis();
    }
    {
        GuestFrame frame(8);  // pr and the pushed -1 (no secondary)
        store<uint32_t>(frame[0], kNoSecondary);
        const ModelEntry model(entry);
        const uint32_t attributes = model.attributes();
        if (model.first_word() >= 0 && attributes != 0) {
            store<uint32_t>(kStoreQueueA, kStoreQueueValue);
            store<uint32_t>(kStoreQueueB, kStoreQueueValue);
            const uint32_t merged = ((attributes | load<uint32_t>(kBaseFlags)) & kAttributeMask) | kAttributeAdd;
            const DrawParameters block(kBlock);
            block.set_attributes(merged);
            block.set_word_0x04(0);
            block.set_source(load<uint32_t>(kSourceA));
            call_game(kEmitVertices, entry, kBlock, kNoSecondary, load<uint32_t>(kSourceB));
        }
    }
    tail_call_game(kMatrixPop, 1);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C1145A6, model_draw_index_unit, game::gfx::model_draw_index_unit)
VS2_GAME_FUNCTION(0x0C1145A8, model_draw_index_lerp, game::gfx::model_draw_index_lerp)
VS2_GAME_FUNCTION(0x0C1146EE, model_draw_index_fast, game::gfx::model_draw_index_fast)
VS2_GAME_FUNCTION(0x0C1146F0, model_draw_index_lerp_fast, game::gfx::model_draw_index_lerp_fast)
VS2_GAME_FUNCTION(0x0C11452E, model_draw_index, game::gfx::model_draw_index)
VS2_GAME_FUNCTION(0x0C11462A, model_draw_index_saved_mtx, game::gfx::model_draw_index_saved_mtx)
VS2_GAME_FUNCTION(0x0C11462C, model_draw_index_saved_mtx_lerp, game::gfx::model_draw_index_saved_mtx_lerp)
VS2_GAME_FUNCTION(0x0C02B5C0, gfx_draw_setup_int, game::gfx::model_begin_draw)
VS2_GAME_FUNCTION(0x0C02B620, gfx_draw_setup_fraction, game::gfx::model_begin_draw_fraction)
VS2_GAME_FUNCTION(0x0C02BD10, gfx_model_push_and_load_basis, game::gfx::model_push_and_load_basis)
VS2_GAME_FUNCTION(0x0C02BDF0, gfx_draw_submit, game::gfx::gfx_draw_submit)
