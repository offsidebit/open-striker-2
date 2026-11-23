// The per-side player panels of the in-play HUD: the rows of cells that show
// each side's players, the three-cell bar drawn for each side and the
// routine that decides, from the match sub-state, which of them to draw.
//
// The HUD code runs on the match controller (the context pointer): its word at
// +0x34 is the match state (s16 phase at +4, s16 sub-state at +0x10), +0x4C and
// +0x50 point at the two team records and +0xC4 is the table of player records.
// The record handed to these routines (called `panel` here) is the HUD's own
// per-panel record; its word at +4 selects the panel kind and from +0x48 it
// holds three 0x20-byte sprite records per side.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"
#include "sh4ctx.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

// Game functions called from here.
constexpr uint32_t kSpriteLayerHideRect = 0x0C122D4E;    // (layer, x0, y0, x1, [stack] y1)
constexpr uint32_t kDrawPowerGauge = 0x0C08E608;         // hud_draw_power_gauge(float)
constexpr uint32_t kSetGaugeValue = 0x0C08E58C;          // hud_set_gauge_value(player, kind, value, max)
constexpr uint32_t kResetPowerGauge = 0x0C08E41C;        // hud_reset_power_gauge(context)
constexpr uint32_t kDrawSlotGauge = 0x0C09B01C;          // hud_draw_slot_gauge(context)
constexpr uint32_t kDrawGaugeLayout = 0x0C09BFD4;        // hud_slide_panel_slots(context, panel)
constexpr uint32_t kDrawBarLayout = 0x0C09C0AA;          // hud_draw_bar_layout(context, panel)
constexpr uint32_t kHideSlotRect = 0x0C09AF72;           // hud_hide_slot_rect(unused, slot, layer)
constexpr uint32_t kDrawSidePanels = 0x0C09B11C;         // hud_draw_side_panels(context, panel)
constexpr uint32_t kDrawPlayerStatus = 0x0C09B1DC;       // hud_draw_side_status(context, panel, side, kind)
constexpr uint32_t kDrawMarkerFlags = 0x0C09B4A8;        // hud_draw_side_marker(context, panel, side, kind)
constexpr uint32_t kDrawPlayerSlot = 0x0C09B67C;         // hud_draw_side_slot(context, panel, side, kind)
constexpr uint32_t kPanelKind = 0x0C09C7A0;              // player_state_two_flag(context, value): 2 or 0
constexpr uint32_t kSetSpriteKind = 0x0C09C6DE;          // player_set_slot_state_word(sprite, value)
constexpr uint32_t kDrawSpriteAt = 0x0C09C6FC;           // hud_alloc_blend_sprite(sprite)
constexpr uint32_t kCellBlinkTest = 0x0C09C1F0;          // hud_cell_blink_on(): 1 or 0

// Word added to the y coordinate of every HUD row (read through its getter
// gd_status_second_word_get in the original, a plain load).
constexpr uint32_t kScreenOriginY = 0x0C362308;

// Match state fields (MatchContext::match_state()).
constexpr uint32_t kStatePhase = 0x04;       // s16
constexpr uint32_t kStateWord8 = 0x08;       // s16, tested in sub-state 17
constexpr uint32_t kStateSubstate = 0x10;    // s16
constexpr int16_t kPhaseInPlay = 3;

// Team record fields.
constexpr uint32_t kTeamFlag292 = 292;       // word: non-zero / 1 tested by the panel selection
constexpr uint32_t kTeamCell180 = 180;       // s8: index of a highlighted bar cell
constexpr uint32_t kTeamCell181 = 181;       // s8: index of the selected bar cell

// Panel record fields.
constexpr uint32_t kPanelValue = 0x04;       // word: panel kind / player count compared with 26
constexpr uint32_t kPanelSprites = 0x48;     // three 0x20-byte sprite records per side
constexpr uint32_t kSideSpritesStride = 96;
constexpr int32_t kPanelValueLimit = 26;

constexpr int32_t kSides = 2;
constexpr int32_t kBarCells = 3;

int16_t substate(ContextPointer context) {
    return load<int16_t>(match::MatchContext(context).match_state() + kStateSubstate);
}

uint32_t team(ContextPointer context, int32_t side) {
    return match::MatchContext(context).team(static_cast<uint32_t>(side));
}

// A 0x20-byte sprite record as drawn by hud_alloc_blend_sprite: three frame numbers, a
// position, the index of the frame to show, a mode word and a layer.
class SpriteRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kFrames = 0x00;        // s16[3]
    static constexpr uint32_t kX = 0x08;             // word
    static constexpr uint32_t kY = 0x0C;             // word
    static constexpr uint32_t kFrameIndex = 0x10;    // word: 0..2
    static constexpr uint32_t kMode = 0x14;          // word
    void set_position(uint32_t x, uint32_t y) const {   // util_set_xy
        store<uint32_t>(at(kX), x);
        store<uint32_t>(at(kY), y);
    }
    void set_frames(uint32_t source) const {             // util_copy_short3
        for (uint32_t i = 0; i < 3; ++i) store<int16_t>(at(kFrames + 2 * i), load<int16_t>(source + 2 * i));
    }
    void set_frame_index(uint32_t index) const { store<uint32_t>(at(kFrameIndex), index); }
    void set_mode(uint32_t mode) const { store<uint32_t>(at(kMode), mode); }
};

}  // namespace

// hud_hide_slot_rect: hides, on sprite layers `layer` and
// `layer + 1`, every sprite lying inside the rectangle of slot row `slot`.
// The row is 48 units wide starting at x = 4; its size is completed by layout
// bytes of the table at 0C1A2A98 (+17314, +17320 and the entry at +17322).
// The first argument is not used.
void hide_slot_rect(uint32_t /*unused*/, uint32_t slotArgument, uint32_t layerArgument) {
    constexpr uint32_t kLayoutEntry = kSpriteLayouts + 17322;
    constexpr uint32_t kExtraWidthA = kSpriteLayouts + 17320, kExtraWidthB = kSpriteLayouts + 17314;
    constexpr uint32_t kEntryWidth = 4, kEntryHalfHeight = 5;
    constexpr uint32_t kRowWidth = 48, kRowX = 4, kRowY = 53, kRowExtraHeight = 2;
    const uint32_t slot = slotArgument & 0xFF;
    const uint32_t layer = layerArgument & 0xFF;

    const uint32_t x0 = slot * kRowWidth + kRowX;
    const uint32_t y0 = load<uint32_t>(kScreenOriginY) + kRowY;
    const uint32_t x1 =
        x0 + load<uint8_t>(kLayoutEntry + kEntryWidth) + load<uint8_t>(kExtraWidthA) + load<uint8_t>(kExtraWidthB);
    const uint32_t y1 = 2 * load<uint8_t>(kLayoutEntry + kEntryHalfHeight) + y0 + kRowExtraHeight;

    // Five saved registers and two locals; each call pushes y1 as its fifth
    // argument, and the first push stays on the stack during the second call.
    GuestFrame frame(28);
    GuestFrame firstPush(4);
    store<uint32_t>(firstPush[0], y1);
    call_game(kSpriteLayerHideRect, layer, x0, y0, x1);
    GuestFrame secondPush(4);
    store<uint32_t>(secondPush[0], y1);
    call_game(kSpriteLayerHideRect, layer + 1, x0, y0, x1);
}

// hud_draw_slot_gauge: while the gauge record (+0x10 of the context) is active (word
// 1) for a player (its word at +0x10 is not -2) with a positive amount (float
// at +0x44), shows that amount on the player's gauge - unless the byte at
// +14680 of the record at +4 is set - and then resets the power gauge when one
// of the two players referenced by the player's linked record (+0xD00: +0x278,
// only when its byte at +0x344 is 1, then +0x274) is in action 61 or 62.
void draw_slot_gauge(ContextPointer context) {
    constexpr uint32_t kGaugeRecord = 0x10, kSettings = 0x04;
    constexpr uint32_t kGaugeActive = 0x00, kGaugePlayer = 0x10, kGaugeAmount = 0x44;
    constexpr int32_t kActive = 1, kNoPlayer = -2;
    constexpr uint32_t kPlayerTable = 0xC4, kPlayerNumber = 14, kPlayerLink = 0xD00;
    constexpr uint32_t kLinkMateA = 0x278, kLinkMateB = 0x274, kLinkMateAFlag = 0x344;
    constexpr uint32_t kActionCode = 17;
    constexpr uint8_t kActionA = 61, kActionB = 62;
    constexpr uint32_t kGaugeHidden = 14680;
    constexpr uint32_t kGaugeKind = 2, kGaugeMax = 60;

    const uint32_t gauge = load<uint32_t>(context.address + kGaugeRecord);
    if (load<int32_t>(gauge + kGaugeActive) != kActive) return;
    if (load<int32_t>(gauge + kGaugePlayer) == kNoPlayer) return;
    if (!(load<float>(gauge + kGaugeAmount) > 0.0f)) return;

    const uint32_t index = load<uint32_t>(load<uint32_t>(context.address + kGaugeRecord) + kGaugePlayer);
    const uint32_t player = load<uint32_t>(context.address + kPlayerTable + 4 * index);
    const uint32_t link = load<uint32_t>(player + kPlayerLink);
    const uint32_t mateA = load<uint32_t>(link + kLinkMateA);
    const uint32_t mateB = load<uint32_t>(link + kLinkMateB);
    const uint32_t settings = load<uint32_t>(context.address + kSettings);
    if (load<int8_t>(settings + kGaugeHidden) == 0) {
        const float amount = load<float>(load<uint32_t>(context.address + kGaugeRecord) + kGaugeAmount);
        GuestFrame frame(20);   // five saved registers
        call_game(kSetGaugeValue, static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)), kGaugeKind,
                  op_ftrc(amount), kGaugeMax);
    }

    const auto in_action = [&](uint32_t mate) {
        return load<uint8_t>(mate + kActionCode) == kActionA || load<uint8_t>(mate + kActionCode) == kActionB;
    };
    if (load<uint8_t>(link + kLinkMateAFlag) == 1 && in_action(mateA)) {
        call_game(kResetPowerGauge, context);
        return;
    }
    if (in_action(mateB)) call_game(kResetPowerGauge, context);
}

// hud_draw_player_info: the in-play player HUD. Outside play (phase 3) or in
// sub-state 18 nothing is drawn. Otherwise it hides the four slot rows, draws
// the power gauge at zero and then, depending on the sub-state and on the HUD
// switch at 0C2E471C, the slot gauge, the gauge layout or the bar layout,
// before drawing the side panels.
void draw_player_info(ContextPointer context, uint32_t panel) {
    constexpr uint32_t kHudSwitch = 0x0C2E471C;
    const uint32_t state = match::MatchContext(context).match_state();
    if (load<int16_t>(state + kStatePhase) != kPhaseInPlay) return;
    if (load<int16_t>(match::MatchContext(context).match_state() + kStateSubstate) == 18) return;

    {
        GuestFrame frame(8);   // one saved register and pr
        call_game(kHideSlotRect, panel, 0u, 0u);
        call_game(kHideSlotRect, panel, 0u, 2u);
        call_game(kHideSlotRect, panel, 1u, 0u);
        call_game(kHideSlotRect, panel, 1u, 2u);
        call_game(kDrawPowerGauge, 0.0f);

        if (load<int8_t>(kHudSwitch) != 0) {
            switch (substate(context)) {
                case 14:
                case 16:
                case 17:
                case 1:
                case 11:
                case 0:
                case 19:
                case 6:
                case 10: break;
                default: call_game(kDrawSlotGauge, context); break;
            }
            const int16_t sub = substate(context);
            const bool skip = sub == 9 || sub == 16 || sub == 17 || sub == 14 || sub == 19;
            if (!skip) {
                if (sub == 2 && load<int32_t>(panel + kPanelValue) > 0) {
                    call_game(kDrawGaugeLayout, context, panel);
                } else {
                    call_game(kDrawBarLayout, context, panel);
                }
            }
        } else {
            if (substate(context) == 11) call_game(kResetPowerGauge, context);
            const int16_t sub = substate(context);
            bool draw = false;
            if (sub == 1) {
                // Both teams' flag words must be set, then the panel limit applies.
                draw = load<uint32_t>(team(context, 0) + kTeamFlag292) != 0 &&
                       load<uint32_t>(team(context, 1) + kTeamFlag292) != 0 &&
                       load<int32_t>(panel + kPanelValue) <= kPanelValueLimit;
            } else if (sub == 2) {
                draw = load<int32_t>(panel + kPanelValue) <= kPanelValueLimit;
            } else if (sub == 11) {
                draw = true;
            }
            if (draw) call_game(kDrawBarLayout, context, panel);
        }
    }
    // The original branches into the side-panel routine after popping its frame.
    call_game(kDrawSidePanels, context, panel);
}

// hud_draw_side_panels: draws both sides' player panels. The sub-state picks the
// drawer: none in the sub-states listed below, the status drawer in 0 (and in
// 1 unless a team's flag word is 1), the marker drawer in 2 past the panel
// limit, the slot drawer otherwise. Each gets the side and the panel kind.
void draw_side_panels(ContextPointer context, uint32_t panel) {
    GuestFrame frame(16);   // three saved registers and pr
    const uint32_t kind = call_game<uint32_t>(kPanelKind, context, load<uint32_t>(panel + kPanelValue));
    for (int32_t side = 0; side < kSides; ++side) {
        uint32_t drawer;
        switch (substate(context)) {
            case 17:
            case 9:
            case 15:
            case 13:
            case 12:
            case 18:
            case 16:
            case 19:
            case 27:
            case 14: continue;
            case 1:
                drawer = (load<int32_t>(team(context, 0) + kTeamFlag292) == 1 ||
                          load<int32_t>(team(context, 1) + kTeamFlag292) == 1)
                             ? kDrawPlayerSlot
                             : kDrawPlayerStatus;
                break;
            case 0: drawer = kDrawPlayerStatus; break;
            case 2:
                drawer = load<int32_t>(panel + kPanelValue) > kPanelValueLimit ? kDrawMarkerFlags : kDrawPlayerSlot;
                break;
            default: drawer = kDrawPlayerSlot; break;
        }
        call_game(drawer, context, panel, static_cast<uint32_t>(side), kind);
    }
}

// hud_draw_bar_layout: draws each side's three-cell bar.
// In sub-states 14 and 16 (and 17 while the state's word at +8 is zero) the
// cells are the panel's own sprite records, the selected one (team byte 181)
// showing frame 1; in sub-state 17 with that word set the side is skipped. In
// the other sub-states one shared sprite record (a local) is placed at each
// cell position of the tables at 0C192E78/0C192E80 with the frames of
// 0C192EB4, showing frame 1 for the selected cell when it is also the
// highlighted one (team byte 180) or the blink test passes, frame 2 for a
// highlighted cell that is not selected.
void draw_bar_layout(ContextPointer context, uint32_t panel) {
    constexpr uint32_t kSideX = 0x0C192E78;          // word per side
    constexpr uint32_t kCellX = 0x0C192E80;          // word per cell
    constexpr uint32_t kCellFrames = 0x0C192EB4;     // s16[3] per cell
    constexpr uint32_t kBarY = 53;
    constexpr uint32_t kSharedSprite = 12;           // local sprite record in the frame

    // Seven saved registers and 44 bytes of locals.
    GuestFrame frame(72);
    const SpriteRecord shared(frame[kSharedSprite]);
    // The original pushes the row offset around the call of the y getter.
    const uint32_t y = load<uint32_t>(kScreenOriginY) + kBarY;
    call_game(kSetSpriteKind, context, shared.address(), load<uint32_t>(panel + kPanelValue));

    for (int32_t side = 0; side < kSides; ++side) {
        const uint32_t sideTeam = team(context, side);
        const int16_t sub = substate(context);
        bool ownCells;
        if (sub == 17) {
            if (load<int16_t>(match::MatchContext(context).match_state() + kStateWord8) != 0) continue;
            ownCells = true;
        } else {
            ownCells = sub == 14 || sub == 16;
        }

        if (ownCells) {
            for (int32_t cell = 0; cell < kBarCells; ++cell) {
                const SpriteRecord sprite(panel + kPanelSprites + kSideSpritesStride * static_cast<uint32_t>(side) +
                                          0x20 * static_cast<uint32_t>(cell));
                sprite.set_frame_index(load<int8_t>(sideTeam + kTeamCell181) == cell ? 1 : 0);
                sprite.set_mode(0);
                call_game(kDrawSpriteAt, sprite.address(), static_cast<uint32_t>(side));
            }
            continue;
        }

        const uint32_t sideX = kSideX + 4 * static_cast<uint32_t>(side);
        for (int32_t cell = 0; cell < kBarCells; ++cell) {
            const uint32_t index = static_cast<uint32_t>(cell);
            shared.set_position(load<uint32_t>(kCellX + 4 * index) + load<uint32_t>(sideX), y);
            shared.set_frames(kCellFrames + 6 * index);
            uint32_t frameIndex = 0;
            if (cell == load<int8_t>(sideTeam + kTeamCell181)) {
                if (cell == load<int8_t>(sideTeam + kTeamCell180) || call_game<int32_t>(kCellBlinkTest) != 0) {
                    frameIndex = 1;
                }
            } else if (cell == load<int8_t>(sideTeam + kTeamCell180)) {
                frameIndex = 2;
            }
            shared.set_frame_index(frameIndex);
            call_game(kDrawSpriteAt, shared.address(), static_cast<uint32_t>(side));
        }
    }
}

// hud_cell_blink_on: the blink phase of a selected cell - on for the first 20 of every 40 counts of the global word
// at 0C2CB0E8 (the counter the random generator also seeds from).
int32_t cell_blink_on() {
    constexpr uint32_t kBlinkCounter = 0x0C2CB0E8;
    constexpr uint32_t kBlinkPeriod = 40, kBlinkOnCounts = 20;
    return game_umod(load<uint32_t>(kBlinkCounter), kBlinkPeriod) < kBlinkOnCounts ? 1 : 0;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09AF72, hud_hide_slot_rect, game::hud::hide_slot_rect)
VS2_GAME_FUNCTION(0x0C09B01C, hud_draw_slot_gauge, game::hud::draw_slot_gauge)
VS2_GAME_FUNCTION(0x0C09AB54, hud_draw_player_info, game::hud::draw_player_info)
VS2_GAME_FUNCTION(0x0C09B11C, hud_draw_side_panels, game::hud::draw_side_panels)
VS2_GAME_FUNCTION(0x0C09C0AA, hud_draw_bar_layout, game::hud::draw_bar_layout)
VS2_GAME_FUNCTION(0x0C09C1F0, hud_cell_blink_on, game::hud::cell_blink_on)
