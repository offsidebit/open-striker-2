// The shot power gauge: three sprites (frames 18420..18422) placed from the
// HUD layout table at 0C1A2A98, either at their resting positions or at the
// gauge's moving position with the bar sprite scaled by the gauge level.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "gfx/sprite_layout.h"
#include "guest.h"
#include "hud/functions.h"
#include "hud/records.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kScreenOriginY = 0x0C362308;      // read through gd_status_second_word_get

constexpr uint32_t kRowA = kSpriteLayouts + 162;            // bytes +4 (width), +5 (height) of two layout rows
constexpr uint32_t kRowB = kSpriteLayouts + 108;
constexpr uint32_t kRowGauge = kSpriteLayouts + 126;
constexpr uint32_t kRowGaugeAlt = kSpriteLayouts + 112;     // byte: used while the alternate flag is set

constexpr uint32_t kShowFrames = 0x0C2E46BC;         // s16: frames left to show the gauge
constexpr uint32_t kAlternate = 0x0C2E46B3;          // s8: also the owner of the shown gauge
constexpr uint32_t kGaugeX = 0x0C2E46B5;             // s8: x of the moving gauge
constexpr uint32_t kGaugeY = 0x0C2E46B7;             // s8: y offset of its bar
constexpr uint32_t kGaugeLevel = 0x0C2E46B8;         // s16: 0..100

constexpr uint32_t kFrameBar = 18420, kFrameEdge = 18421, kFrameBack = 18422;
constexpr uint32_t kSpriteWidth = 16;                // float of a sprite record, scaled by the level

uint32_t row_bottom(uint32_t first, uint32_t second) {
    return load<uint32_t>(kScreenOriginY) + LayoutEntry(first).height() + LayoutEntry(second).height();
}

}  // namespace

// hud_draw_power_gauge: while the gauge is shown (more than one frame left)
// and `level` is non-zero, places it at its moving position - x from the
// layout (alternate or normal), the bar scaled by the level at 0C2E46B8 - and
// counts a frame off. Otherwise it puts the six sprites of both resting
// gauges back and ends the last showing frame.
void draw_power_gauge(float level) {
    // Six saved registers, pr and two locals.
    GuestFrame frame(36);
    if (load<int16_t>(kShowFrames) > 1 && !(level == 0.0f)) {
        if (load<int8_t>(kAlternate) == 0) {
            store<int8_t>(kGaugeX, static_cast<int8_t>(2 * LayoutEntry(kRowGauge).width_signed() + 1));
        } else {
            store<int8_t>(kGaugeX, static_cast<int8_t>(75 - 3 * load<int8_t>(kRowGaugeAlt)));
        }
        store<int8_t>(
            kGaugeY, static_cast<int8_t>(LayoutEntry(kRowB).height_signed() + LayoutEntry(kRowA).height_signed() + 32));
        const auto x = [] { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kGaugeX))); };
        call::sprite_layer_alloc(1u, x(), row_bottom(kRowA, kRowB) + 32, kFrameBack);
        call::sprite_layer_alloc(1u, x(), row_bottom(kRowA, kRowB) + 35, kFrameEdge);
        const uint32_t barY = load<uint32_t>(kScreenOriginY) + static_cast<uint32_t>(load<int8_t>(kGaugeY));
        const uint32_t bar = call::sprite_layer_alloc(0u, x() + 1, barY, kFrameBar);
        if (bar != 0) {
            constexpr float kPercent = 100.0f;
            const float scale = static_cast<float>(load<int16_t>(kGaugeLevel)) / kPercent;
            store<float>(bar + kSpriteWidth, load<float>(bar + kSpriteWidth) * scale);
        }
        store<int16_t>(kShowFrames, static_cast<int16_t>(load<int16_t>(kShowFrames) - 1));
        return;
    }

    // The resting gauges: one at x = 2 * width + 1, one at x = 75 - 3 * width.
    const uint32_t left = 2 * LayoutEntry(kRowGauge).width();
    call::sprite_layer_free_at_position(1u, left + 1, row_bottom(kRowA, kRowB) + 32, kFrameBack);
    call::sprite_layer_free_at_position(0u, 2 * LayoutEntry(kRowGauge).width() + 2, row_bottom(kRowA, kRowB) + 32,
                                        kFrameBar);
    call::sprite_layer_free_at_position(1u, 2 * LayoutEntry(kRowGauge).width() + 1, row_bottom(kRowA, kRowB) + 35,
                                        kFrameEdge);
    const auto right = [] { return 0u - 3 * LayoutEntry(kRowB).width(); };
    call::sprite_layer_free_at_position(1u, right() + 75, row_bottom(kRowA, kRowB) + 32, kFrameBack);
    call::sprite_layer_free_at_position(0u, right() + 76, row_bottom(kRowA, kRowB) + 32, kFrameBar);
    call::sprite_layer_free_at_position(1u, right() + 75, row_bottom(kRowA, kRowB) + 35, kFrameEdge);
    if (load<int16_t>(kShowFrames) == 1) store<int16_t>(kShowFrames, 0);
}

// hud_set_gauge_value: shows `value` on the gauge of (`owner`, `kind`) for
// `frames` frames. For the gauge already shown only the level and the
// remaining frames (frames - 1) change; a different gauge first ends the
// current one (one frame left, drawn at level 0) and then takes its place.
void set_gauge_value(int32_t owner, int32_t kind, uint32_t value, uint32_t frames) {
    constexpr uint32_t kOwner = kAlternate;          // s8: the gauge's owner (its byte doubles as the flag)
    constexpr uint32_t kKind = 0x0C2E46B4;           // s8
    constexpr uint32_t kFramesCopy = 0x0C2E46BA;     // s16
    GuestFrame frame(24);   // one saved register, pr and four locals
    if (load<int16_t>(kShowFrames) != 0) {
        if (owner == load<int8_t>(kOwner) && kind == load<int8_t>(kKind)) {
            store<int16_t>(kShowFrames, static_cast<int16_t>(frames - 1));
            store<int16_t>(kGaugeLevel, static_cast<int16_t>(value));
            return;
        }
        store<int16_t>(kShowFrames, 1);
        call::hud_draw_power_gauge(0.0f);
    }
    store<int8_t>(kOwner, static_cast<int8_t>(owner));
    store<int8_t>(kKind, static_cast<int8_t>(kind));
    store<int16_t>(kGaugeLevel, static_cast<int16_t>(value));
    store<int16_t>(kFramesCopy, static_cast<int16_t>(frames));
    store<int16_t>(kShowFrames, static_cast<int16_t>(frames));
}

// hud_reset_power_gauge: in play (phase 3) with the state's halfword at +6
// set and outside sub-state 13, hides the gauge (no frames left, no owner
// and kind) and, except in sub-state 11, puts both resting gauges back. The
// original places the first two sprites of the right-hand gauge without the
// screen origin word in their y.
void reset_power_gauge(ContextPointer context) {
    constexpr uint32_t kMatchState = 0x34, kStatePhase = 4, kStateWord6 = 6, kStateSubstate = 0x10;
    constexpr uint32_t kKind = 0x0C2E46B4;
    // Six saved registers, pr and a local.
    GuestFrame frame(32);
    const auto state = [&] { return load<uint32_t>(context.address + kMatchState); };
    if (load<int16_t>(state() + kStatePhase) != 3) return;
    if (load<int16_t>(state() + kStateWord6) == 0) return;
    if (load<int16_t>(state() + kStateSubstate) == 13) return;
    store<int16_t>(kShowFrames, 0);
    store<int8_t>(kKind, -1);
    store<int8_t>(kAlternate, -1);
    if (load<int16_t>(state() + kStateSubstate) == 11) return;

    call::sprite_layer_free_at_position(1u, 2 * LayoutEntry(kRowGauge).width() + 1, row_bottom(kRowA, kRowB) + 32,
                                        kFrameBack);
    call::sprite_layer_free_at_position(0u, 2 * LayoutEntry(kRowGauge).width() + 2, row_bottom(kRowA, kRowB) + 32,
                                        kFrameBar);
    call::sprite_layer_free_at_position(1u, 2 * LayoutEntry(kRowGauge).width() + 1, row_bottom(kRowA, kRowB) + 35,
                                        kFrameEdge);
    const auto bottom_without_origin = [] {
        return static_cast<uint32_t>(LayoutEntry(kRowA).height()) + LayoutEntry(kRowB).height();
    };
    const auto right = [] { return 0u - 3 * LayoutEntry(kRowB).width(); };
    call::sprite_layer_free_at_position(1u, right() + 75, bottom_without_origin() + 32, kFrameBack);
    call::sprite_layer_free_at_position(0u, right() + 76, bottom_without_origin() + 32, kFrameBar);
    call::sprite_layer_free_at_position(1u, right() + 75, row_bottom(kRowA, kRowB) + 35, kFrameEdge);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08E608, hud_draw_power_gauge, game::hud::draw_power_gauge)
VS2_GAME_FUNCTION(0x0C08E58C, hud_set_gauge_value, game::hud::set_gauge_value)
VS2_GAME_FUNCTION(0x0C08E41C, hud_reset_power_gauge, game::hud::reset_power_gauge)
