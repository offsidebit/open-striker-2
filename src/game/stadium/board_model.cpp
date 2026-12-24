// The scrolling board models of the stadium (board_numbers.cpp draws them as the last step of each board).
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "gfx/native_mesh.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kModelRecords = 0x0C302CCC;      // pointers to the model records, by model id
constexpr uint32_t kBoardFrame = 20;                // stadium record: the animation counter
constexpr uint32_t kScrollSteps = 7, kScrollMask = 1023;
constexpr uint32_t kScrollOffsets = 136, kOffsetStride = 32;   // model record: four floats, 32 bytes apart
constexpr float kScrollRange = 1024.0f;
constexpr float kSkew = 0x1.333332p-2f;             // 0.29999998 (0x3E999999)
static_assert(__builtin_bit_cast(uint32_t, kSkew) == 0x3E999999u);

}  // namespace

// stadium_board_draw_scrolled_model @0C0FCD9C(board, model, reversed, offset): sets
// the scroll offsets of the model's record - the board's counter plus `offset`, divided by 7, doubled and cut to 10
// bits, as a fraction of 1024 - to (phase + skew, phase + skew, phase, phase) with skew 0.3, or -0.3 when `reversed`,
// and draws the model (a tail call).
void draw_scrolled_model(uint32_t board, uint32_t model, uint32_t reversed, uint32_t offset) {
    uint32_t modelId;
    {
        GuestFrame frame(8);   // pr and the saved model id
        store<uint16_t>(frame[0], static_cast<uint16_t>(model));
        const uint32_t record = load<uint32_t>(kModelRecords + (static_cast<uint32_t>(load<int16_t>(frame[0])) << 2));
        const uint32_t counter = load<uint32_t>(board + kBoardFrame) + offset;
        const uint32_t quotient = game_udiv(counter, kScrollSteps);
        g_cpu.t = reversed == 0;
        const float phase = static_cast<float>(static_cast<int32_t>(kScrollMask & (quotient << 1))) / kScrollRange;
        const float skew = reversed == 0 ? kSkew : -kSkew;
        const float shifted = phase + skew;
        uint32_t slot = record + kScrollOffsets;
        gfx::native_meshes_written(slot, 3 * kOffsetStride + 4);
        store<float>(slot, shifted);
        slot += kOffsetStride;
        store<float>(slot, shifted);
        slot += kOffsetStride;
        store<float>(slot, phase);
        slot += kOffsetStride;
        store<float>(slot, phase);
        modelId = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame[0])));
    }
    call::model_draw_index_saved_mtx.tail(modelId);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FCD9C, stadium_board_draw_scrolled_model, game::stadium::draw_scrolled_model)
