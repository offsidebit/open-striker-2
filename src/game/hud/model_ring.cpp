// A selection screen's ring of models with its panel: the panel of sprites for the item in front, then every item
// of the ring as a model placed around a circle of radius 400 (scaled to 1/100), turned by the ring's turn offset
// and spun by its own angle. While the ring turns, the items next to the front ones also leave two fading images at
// earlier turn offsets. Which screen uses it is not known (no call in the sessions recorded so far).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "hud/matrix_steps.h"
#include "libc/runtime.h"
#include "math/fsca.h"

namespace vs2::game::hud {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kClearLayerFlags = 0x0C122CC0;   // sprite_layer_clear_flags_all()
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;   // hud_place_panel_cells(layer)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(sprite, x, y, z)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;  // hud_draw_sprite_scaled(sprite, x, y, z, alpha)
constexpr uint32_t kSetDrawScale = 0x0C02B420;      // gfx_set_ctx_1(scale)
constexpr uint32_t kDrawModel = 0x0C1145A6;         // model_draw_index_unit(model)
constexpr uint32_t kDrawModelFaded = 0x0C1145A8;    // model_draw_index_lerp(model, fraction)

// Per item kind: a 16-byte row of panel sprites (s16), the x of its title sprite (s16) and its model (s16).
constexpr uint32_t kPanelSprites = 0x0C12DCA0;
constexpr uint32_t kPanelSpritesRow = 16;
constexpr uint32_t kTitleX = 0x0C12DC8C;
constexpr uint32_t kItemModels = 0x0C12DD40;

// Ring record (the argument).
constexpr uint32_t kRingFront = 0x00;       // s8: the position of the item in front
constexpr uint32_t kRingSpins = 0x02;       // u16 per position: the item's own spin
constexpr uint32_t kRingTurn = 0x16;        // s8: turn offset, in 1/30 of a position
constexpr uint32_t kRingEarlierTurns = 0x17;  // s8 at +3 * image: turn offsets of the two fading images
constexpr uint32_t kRingCount = 0x1E;       // s8: number of items
constexpr uint32_t kRingKinds = 0x1F;       // s8 per position: item kind
constexpr int8_t kNoImage = 30;             // an earlier turn of +-30 (a whole position) leaves no image

constexpr uint32_t kContextState = 52;      // match context: the state record
constexpr uint32_t kStateClock = 44;        // word: frame counter
constexpr int32_t kPulsePeriod = 60;

constexpr float kSpriteDepth = 0x1.04d55p-9f;    // 0.00199 (0x3B026AA8)
constexpr float kPanelDepth = 0x1.0385c4p-9f;    // 0.00198 (0x3B01C2E2)
constexpr float kModelScale = 0.01f;             // 0x3C23D70A
constexpr float kRingRadius = 400.0f;
constexpr float kFirstImageFraction = 0x1.333332p-1f;   // the game's 0.6 (0x3F199999)
constexpr float kImageFractionStep = 0x1.999998p-3f;    // the game's 0.2 (0x3E4CCCCC)
constexpr int32_t kTurnSteps = 30;

void draw_sprite(int16_t sprite, float x, float y, float depth) {
    call_game<void>(kDrawUnitSprite, static_cast<uint32_t>(static_cast<int32_t>(sprite)), x, y, depth);
}

// Pulses between 0.4 and 1.0 with the frame counter (period 60 frames).
float pulse_alpha(ContextPointer context) {
    const uint32_t state = load<uint32_t>(context.address + kContextState);
    const int32_t phase = game_mod(load<int32_t>(state + kStateClock), kPulsePeriod) - kPulsePeriod / 2;
    return std::fabs(static_cast<float>(phase)) / 50.0f + 0x1.999998p-2f;   // the game's 0.4 (0x3ECCCCCC)
}

int32_t ring_slot(uint32_t ring, int32_t index) {
    return game_mod(load<int8_t>(ring + kRingFront) + index, load<int8_t>(ring + kRingCount));
}

// XMTRX for the item at `index` with the ring turned by `turn` / 30 positions: scaled to 1/100, turned about y to
// its place, moved out to the circle and spun about y by its own angle.
void place_item(uint32_t ring, int32_t index, int8_t turn) {
    vu::load_identity();
    matrix_steps::scale_columns(kModelScale, kModelScale, kModelScale);
    call_game<void>(kSetDrawScale, kModelScale);
    const int32_t count = load<int8_t>(ring + kRingCount);
    const int32_t place = game_div(index * 65535, count);
    const int32_t turnSteps = static_cast<int32_t>(multiply_32(kTurnSteps, static_cast<uint32_t>(count)));
    const math::SineCosine around =
        math::fsca_sin_cos(static_cast<uint32_t>(place + game_div(turn * 65535, turnSteps)));
    vu::rotate_y(around.sin, around.cos);
    vu::translate(0.0f, 0.0f, kRingRadius);
    const uint32_t spin = load<uint16_t>(ring + kRingSpins + 2 * static_cast<uint32_t>(ring_slot(ring, index)));
    const math::SineCosine own = math::fsca_sin_cos(spin << 7);
    vu::rotate_y(own.sin, own.cos);
}

}  // namespace

void draw_model_ring(uint32_t ring, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;   // r8..r13, fr12..fr15, pr, macl and two words of locals
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    vu::require_single_moves("hud_draw_model_ring entered with FPSCR.SZ=1");

    const uint32_t frontKind = static_cast<uint32_t>(
        static_cast<int32_t>(load<int8_t>(ring + kRingKinds + static_cast<uint32_t>(load<int8_t>(ring + kRingFront)))));
    const uint32_t panel = kPanelSprites + kPanelSpritesRow * frontKind;
    call_game<void>(kClearLayerFlags);
    call_game<void>(kPlacePanelCells, 4u);
    draw_sprite(20933, 0.0f, 32.0f, kSpriteDepth);
    draw_sprite(20932, 88.0f, 104.0f, kSpriteDepth);
    call_game<void>(kDrawSpriteScaled, 20916u, 24.0f, 224.0f, kPanelDepth, pulse_alpha(context));
    call_game<void>(kDrawSpriteScaled, 20917u, 592.0f, 224.0f, kPanelDepth, pulse_alpha(context));
    draw_sprite(20999, 552.0f, 416.0f, kSpriteDepth);
    draw_sprite(21000, 576.0f, 416.0f, kSpriteDepth);
    draw_sprite(20934, 80.0f, 368.0f, kSpriteDepth);
    draw_sprite(20935, 264.0f, 368.0f, kSpriteDepth);
    draw_sprite(20936, 80.0f, 392.0f, kSpriteDepth);
    draw_sprite(20937, 272.0f, 392.0f, kSpriteDepth);
    draw_sprite(20938, 392.0f, 392.0f, kSpriteDepth);
    draw_sprite(load<int16_t>(panel + 2), 160.0f, 368.0f, kSpriteDepth);
    draw_sprite(load<int16_t>(panel + 4), 384.0f, 368.0f, kSpriteDepth);
    draw_sprite(load<int16_t>(panel + 6), 200.0f, 392.0f, kSpriteDepth);
    draw_sprite(load<int16_t>(panel + 8), 336.0f, 392.0f, kSpriteDepth);
    draw_sprite(load<int16_t>(panel + 10), 528.0f, 392.0f, kSpriteDepth);
    // The title: its x comes from the kind (the item in front, read again).
    const uint32_t titleKind = static_cast<uint32_t>(
        static_cast<int32_t>(load<int8_t>(ring + kRingKinds + static_cast<uint32_t>(load<int8_t>(ring + kRingFront)))));
    const float titleX = static_cast<float>(load<int16_t>(kTitleX + 2 * titleKind));
    draw_sprite(load<int16_t>(panel), titleX, 96.0f, kPanelDepth);

    for (int32_t index = 0; index < load<int8_t>(ring + kRingCount); ++index) {
        const uint32_t kind = static_cast<uint32_t>(
            static_cast<int32_t>(load<int8_t>(ring + kRingKinds + static_cast<uint32_t>(ring_slot(ring, index)))));
        const uint32_t model = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kItemModels + 2 * kind)));
        place_item(ring, index, load<int8_t>(ring + kRingTurn));
        call_game<void>(kDrawModel, model);

        // The fading images: only the first two items and the last.
        for (int32_t image = 1; image < 3; ++image) {
            if (index >= 2 && index != load<int8_t>(ring + kRingCount) - 1) continue;
            const uint32_t earlierTurn = ring + kRingEarlierTurns + 3 * static_cast<uint32_t>(image);
            if (load<int8_t>(earlierTurn) == kNoImage || load<int8_t>(earlierTurn) == -kNoImage) continue;
            place_item(ring, index, load<int8_t>(earlierTurn));
            call_game<void>(kDrawModelFaded, model,
                            kFirstImageFraction - static_cast<float>(image) * kImageFractionStep);
        }
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C084B8C, hud_draw_model_ring, game::hud::draw_model_ring)
