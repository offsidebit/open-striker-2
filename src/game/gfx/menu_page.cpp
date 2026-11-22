// One page of a four-row menu list: each row is a sprite chosen from a grid of 2-byte cells, drawn at a position
// that depends on the page and row, fading in as the row's slot comes into view and pulsing with the game clock.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kSpriteTable = 0x0C192D20;       // s16 sprite ids, indexed by the cell's second byte

constexpr uint32_t kCellsOffset = 15;               // first cell byte, in the cell grid
constexpr uint32_t kCellBytes = 2;                  // a cell holds a kind byte (+0) and a sprite index (+1)
constexpr uint32_t kRowsPerPage = 4;
constexpr int32_t kPageColumns = 4, kLastLowColumn = 3;
constexpr int8_t kPlainCell = 112;                  // cells of this kind are drawn half-faded without the pulse

constexpr uint32_t kClockHolder = 52, kClockObject = 44;   // context +52 -> object, whose word +44 is the clock
constexpr int32_t kPulsePeriod = 60, kPulseCentre = 30;

constexpr uint32_t kFrameBytes = 52;   // six saved registers, four saved floats, pr and 8 bytes of locals

constexpr float kColumnBase = 16.0f, kColumnStep = 152.0f, kColumnShift = 8.0f;
constexpr float kLowPageY = 100.0f, kHighPageY = 260.0f, kRowStep = 24.0f, kRowShift = 56.0f;
constexpr float kFadeSpan = 20.0f;
constexpr int32_t kRowSpan = 40, kRowLead = 20;
constexpr float kPulseWidth = 50.0f, kPulseFloor = 0x1.999998p-2f;   // 0.4 as the game stores it (0x3ECCCCCC)
constexpr float kPlainAlpha = 0.5f;
constexpr float kUnitScale = 1.0f;
constexpr float kDepth = 0x1.0385c4p-9f;   // 0.00198 as the game stores it (0x3B01C2E2)

}  // namespace

// Draws the four rows of page `index % 4` (the column) of the grid at `cells`; `index` above 3 selects a lower
// band of the screen. Row i is drawn only once `limit` passes its slot at 40 * i + 20, fading in over 20 units.
void hud_draw_menu_page(ContextPointer context, uint32_t cells, int32_t index, int32_t limit) {
    GuestFrame frame(kFrameBytes);

    const int32_t column = index % kPageColumns;
    const float page_y = index > kLastLowColumn ? kHighPageY : kLowPageY;
    const float x = kColumnStep * static_cast<float>(column) + kColumnBase + kColumnShift;
    const uint32_t row_base = static_cast<uint32_t>(index) * kRowsPerPage;

    for (int32_t row = 0; row < static_cast<int32_t>(kRowsPerPage); ++row) {
        const int32_t slot = row * kRowSpan;
        if (!(limit > slot + kRowLead)) continue;

        float fade = static_cast<float>(limit - slot - kRowLead) / kFadeSpan;
        if (fade > 1.0f) fade = 1.0f;
        const float y = kRowStep * static_cast<float>(row) + page_y + kRowShift;
        const uint32_t cell = cells + kCellsOffset + (row_base + static_cast<uint32_t>(row)) * kCellBytes;

        float alpha;
        if (load<int8_t>(cell) != kPlainCell) {
            const uint32_t clock = load<uint32_t>(load<uint32_t>(context.address + kClockHolder) + kClockObject);
            const int32_t phase = game_mod(static_cast<int32_t>(clock) + kPulseCentre, kPulsePeriod);
            const float pulse = std::fabs(static_cast<float>(phase - kPulseCentre));
            alpha = fade * (pulse / kPulseWidth + kPulseFloor);
        } else {
            alpha = fade * kPlainAlpha;
        }
        const uint32_t sprite = static_cast<uint32_t>(static_cast<int32_t>(
            load<int16_t>(kSpriteTable + kCellBytes * static_cast<uint32_t>(load<int8_t>(cell + 1)))));
        call_game(kDrawSpriteAlpha, sprite, x, y, kUnitScale, kUnitScale, kDepth, alpha);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C08A0F6, hud_draw_menu_page, game::gfx::hud_draw_menu_page)
