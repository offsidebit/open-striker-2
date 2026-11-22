// Per-frame steps of the player panel record (the HUD's panel state; the
// first argument of these functions): its +0x04 / +0x08 / +0x0C counters,
// the +0x10 / +0x14 redraw flags and the +0x18 / +0x1C floats.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kStateTwoFlag = 0x0C09C7A0;     // player_state_two_flag(word): layer for the slots
constexpr uint32_t kHideSlotRect = 0x0C09AF72;     // hud_hide_slot_rect(unused, slot, layer)
constexpr uint32_t kDrawPlayerSlot = 0x0C09B67C;   // hud_draw_side_slot(panel, slot, layer)
constexpr uint32_t kNoopWithStackArgument = 0x0C116BE4;    // util_noop_0c116be4(0, 41, 63, 45, [stack] 1)
constexpr uint32_t kMeterUpdate = 0x0C09C228;      // hud_panel_reset_meters(panel)
constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;  // gfx_set_slot_position(slot, x, y)
constexpr uint32_t kSlotCount = 2;
constexpr uint32_t kResetPowerGauge = 0x0C08E41C;  // hud_reset_power_gauge(context)
constexpr uint32_t kPlaceRecordSprite = 0x0C09C738;    // hud_place_record_sprite(sprite)
constexpr uint32_t kDrawSpriteAt = 0x0C09C6FC;     // hud_alloc_blend_sprite(sprite)
constexpr uint32_t kSetSpriteKind = 0x0C09C6DE;    // player_set_slot_state_word(sprite, value)
constexpr uint32_t kScreenOriginY = 0x0C12251A;    // engine_word_0c362308_get()

// The panel's sprite records: three of 0x20 bytes per slot from +0x48; +0x0C
// is a sprite's y.
constexpr uint32_t kPanelSprites = 0x48, kSlotSpritesStride = 96, kSpriteBytes = 32, kSpriteY = 0x0C;
constexpr uint32_t kSpritesPerSlot = 3;
constexpr uint32_t kSpriteRowY = 53;               // below the screen origin

// The player panel record: counters and redraw flags (see the functions below), then the placed sprites.
class PanelRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t kind_counter() const { return load<int32_t>(at(0x04)); }     // also the sprite kind of every slot sprite
    uint32_t kind_counter_word() const { return load<uint32_t>(at(0x04)); }
    void set_kind_counter(uint32_t v) const { store<uint32_t>(at(0x04), v); }
    int32_t meter_counter_a() const { return load<int32_t>(at(0x08)); }
    int32_t meter_counter_b() const { return load<int32_t>(at(0x0C)); }
    void set_redraw_b(uint32_t v) const { store<uint32_t>(at(0x10), v); }
    void set_redraw_a(uint32_t v) const { store<uint32_t>(at(0x14), v); }
    void set_float_18(float v) const { store<float>(at(0x18), v); }
    void set_float_1c(float v) const { store<float>(at(0x1C), v); }
};

uint32_t panel_sprite(uint32_t panel, uint32_t slot, uint32_t index) {
    return panel + kPanelSprites + kSlotSpritesStride * slot + kSpriteBytes * index;
}

}  // namespace

// hud_panel_redraw_slots: raises both redraw flags, then for each of the two slots
// clears its rectangle and redraws it on the layer player_state_two_flag
// picks from the panel's +0x04 counter.
void panel_redraw_slots(uint32_t panel_address) {
    const PanelRecord panel(panel_address);
    // Saved r10..r13 and pr.
    GuestFrame frame(20);
    panel.set_redraw_a(1);
    panel.set_redraw_b(1);
    const int32_t layer = call_game<int32_t>(kStateTwoFlag, panel.kind_counter_word());
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        call_game(kHideSlotRect, panel_address, slot, layer);
        call_game(kDrawPlayerSlot, panel_address, slot, layer);
    }
}

// hud_panel_update_meter: runs the meter update while either of the +0x08/+0x0C
// counters is positive; a positive +0x04 counter resets slot positions 2
// and 3 and clears it and the two floats.
void panel_update_meter(uint32_t panel_address) {
    const PanelRecord panel(panel_address);
    // Saved r13 and pr.
    GuestFrame frame(8);
    {
        GuestFrame push(4);
        store<uint32_t>(push[0], 1);
        call_game(kNoopWithStackArgument, 0, 41, 63, 45);
    }
    if (panel.meter_counter_a() > 0 || panel.meter_counter_b() > 0) call_game(kMeterUpdate, panel_address);
    if (!(panel.kind_counter() > 0)) return;
    call_game(kSetSlotPosition, 2, 0, 0);
    call_game(kSetSlotPosition, 3, 0, 0);
    panel.set_kind_counter(0);
    panel.set_float_1c(0.0f);
    panel.set_float_18(0.0f);
}

// hud_panel_place_sprites: re-places the panel's sprites: for each slot and each of its
// three sprites, sets the sprite's kind from the panel's +0x04 counter and
// places it; outside sub-state 9 also moves it to row 53 below the screen
// origin and draws it.
void panel_place_sprites(ContextPointer context, uint32_t panel_address) {
    const PanelRecord panel(panel_address);
    constexpr int16_t kSubstateHidden = 9, kSubstate11 = 11, kSubstate2 = 2;
    GuestFrame frame(32);    // saved r8..r13, pr and the panel
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        for (uint32_t index = 0; index < kSpritesPerSlot; ++index) {
            const uint32_t sprite = panel_sprite(panel_address, slot, index);
            call_game(kSetSpriteKind, sprite, panel.kind_counter_word());
            call_game(kPlaceRecordSprite, sprite, slot);
            if (HudMatchState(match::MatchContext(context).match_state()).substate() == kSubstateHidden) continue;
            // Tests whose outcomes all continue at the same instruction, kept
            // as the original makes them (one read of the sub-state for both).
            const int16_t substate = HudMatchState(match::MatchContext(context).match_state()).substate();
            if (substate != kSubstate11 && substate == kSubstate2) {
                static_cast<void>(panel.kind_counter() > 0);
            }
            store<uint32_t>(sprite + kSpriteY, call_game<uint32_t>(kScreenOriginY) + kSpriteRowY);
            call_game(kDrawSpriteAt, sprite, slot);
        }
    }
}

// hud_update_panel: the panel's per-frame update: the meter, the power gauge
// reset, the slots' redraw and (as a tail call) the sprites' placement.
void panel_update(ContextPointer context, uint32_t panel) {
    constexpr uint32_t kMeterStep = 0x0C09AAF8;    // hud_panel_update_meter(panel)
    constexpr uint32_t kRedrawSlots = 0x0C09B0C4;  // hud_panel_redraw_slots(panel)
    constexpr uint32_t kPlaceSprites = 0x0C09AD32; // hud_panel_place_sprites(panel)
    {
        GuestFrame frame(8);    // saved r13 and pr
        call_game(kMeterStep, panel);
        call_game(kResetPowerGauge, context);
        call_game(kRedrawSlots, panel);
    }
    tail_call_game(kPlaceSprites, context, panel);
}

// hud_panel_clear_slots: resets the power gauge and clears both slots' rectangles on
// layers 0 and 2, then puts every panel sprite on row 53 below the screen
// origin and places it.
void panel_clear_slots(ContextPointer context, uint32_t panel) {
    GuestFrame frame(28);    // saved r8..r13 and pr
    call_game(kResetPowerGauge, context);
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        call_game(kHideSlotRect, panel, slot, 0u);
        call_game(kHideSlotRect, panel, slot, 2u);
    }
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        for (uint32_t index = 0; index < kSpritesPerSlot; ++index) {
            const uint32_t sprite = panel_sprite(panel, slot, index);
            store<uint32_t>(sprite + kSpriteY, call_game<uint32_t>(kScreenOriginY) + kSpriteRowY);
            call_game(kPlaceRecordSprite, sprite, slot);
        }
    }
}

// hud_panel_reset_meters (0C09C228): for each side, when its slot of the match record is in state 37 or its
// word +0x14 is 1, calls the stub 0C116BE4 with a rectangle around row 53 below the screen origin and puts
// slots 2 and 3 back at the origin with their flag 0 cleared; then clears the side's meter counter (+0x08 /
// +0x0C), its float (+0x20 / +0x24) and its word at +0x108 / +0x10C, whatever the slot's state.
void panel_reset_meters(ContextPointer context, uint32_t panel_address) {
    constexpr int8_t kSlotStateFinished = 37;     // the state code tested (meaning not identified)
    constexpr uint32_t kSlotWord14 = 0x14, kSlotWordSet = 1;
    constexpr uint32_t kMeterCounters = 0x08, kMeterFloats = 0x20, kMeterWords = 0x108;
    constexpr uint32_t kRectLeft = 12, kRectRight = 19, kRectStep = 30;
    constexpr uint32_t kClearLayerFlag = 0x0C122C3C;   // sprite_layer_clear_flag0_all(layer)
    // Saved r8..r13, fr15, pr and two locals.
    GuestFrame frame(40);
    for (uint32_t side = 0; side < kSlotCount; ++side) {
        const match::SlotRecord slot = match::MatchRecord(context).slot(side);
        if (slot.state() == kSlotStateFinished || load<uint32_t>(slot.address() + kSlotWord14) == kSlotWordSet) {
            const uint32_t row = call_game<uint32_t>(kScreenOriginY) + kSpriteRowY;
            {
                const PushedWords pushed{1};
                call_game(kNoopWithStackArgument, kRectLeft + kRectStep * side, row + 1,
                          kRectRight + kRectStep * side, row + 3);
            }
            call_game(kSetSlotPosition, 2, 0, 0);
            call_game(kClearLayerFlag, 2);
            call_game(kSetSlotPosition, 3, 0, 0);
            call_game(kClearLayerFlag, 3);
        }
        store<uint32_t>(panel_address + kMeterCounters + 4 * side, 0);
        store<float>(panel_address + kMeterFloats + 4 * side, 0.0f);
        store<uint32_t>(panel_address + kMeterWords + 4 * side, 0);
    }
}

// hud_panel_start (0C09ADE6): resets the meters; then, in match phase 3 only, sets the panel's kind counter to
// 52 and for each side: hides its slot rectangle on layer 0, draws its side marker on layer 2, puts slots 2
// and 3 back at the origin, sets the team's word +0x124 to 1 and its byte +0x121 to 0 or 1 from the slot's
// state (see below), forced to 0 for a slot in state 37 or with word +0x14 set.
void panel_start(ContextPointer context, uint32_t panel_address) {
    constexpr int32_t kPhaseShown = 3;
    constexpr uint32_t kStartKind = 52;
    constexpr int8_t kSlotStateFinished = 37;
    constexpr uint32_t kSlotWord14 = 0x14, kSlotWordSet = 1;
    constexpr uint32_t kGetSlotState = 0x0C0AC750;     // match_get_slot_state(side)
    constexpr uint32_t kSlotStub = 0x0C116BF0;         // util_noop_0c116bf0(state, value, flag): an empty stub
    constexpr uint32_t kDrawSideMarker = 0x0C09B4A8;   // hud_draw_side_marker(panel, side, layer)
    constexpr uint32_t kTeamShown = 0x124, kTeamOrder = 0x121;
    // Three bytes per slot state; bytes 0 and 1 index the rank table below.
    constexpr uint32_t kStatePairs = 0x0C17ADBE, kPairBytes = 3;
    constexpr uint32_t kRanks = 0x0C17AD74;            // s8 per entry
    constexpr int16_t kStubValueA[2] = {55, 61}, kStubValueB[2] = {58, 64};
    const auto special = [](const match::SlotRecord& slot) {
        return slot.state() == kSlotStateFinished || load<uint32_t>(slot.address() + kSlotWord14) == kSlotWordSet;
    };
    const auto rank = [](uint32_t index) {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kRanks + index)));
    };
    // Saved r8..r13, pr and three locals.
    GuestFrame frame(40);
    call_game(kMeterUpdate, panel_address);
    if (HudMatchState(match::MatchContext(context).match_state()).phase() != kPhaseShown) return;
    PanelRecord(panel_address).set_kind_counter(kStartKind);
    {
        const PushedWords pushed{0};
        call_game(kNoopWithStackArgument, 0, 41, 63, 45);
    }
    // (At the top of each side the original also loads, and discards, a few team and slot fields.)
    for (uint32_t side = 0; side < kSlotCount; ++side) {
        const int32_t valueA = kStubValueA[side], valueB = kStubValueB[side];
        call_game(kSlotStub, call_game<uint32_t>(kGetSlotState, side), valueA, 1);
        call_game(kSlotStub, call_game<uint32_t>(kGetSlotState, side), valueB, 0);
        call_game(kHideSlotRect, panel_address, side, 0u);
        call_game(kDrawSideMarker, panel_address, side, 2u);
        call_game(kSetSlotPosition, 2, 0, 0);
        call_game(kSetSlotPosition, 3, 0, 0);
        const match::MatchContext match(context);
        store<uint32_t>(match.team(side) + kTeamShown, 1);
        const uint32_t pair = kStatePairs + kPairBytes * static_cast<uint32_t>(static_cast<int32_t>(
                                                             match::MatchRecord(context).slot(side).state()));
        // Signed ranks compared unsigned, as the original does.
        const bool firstRanksHigher = rank(load<uint8_t>(pair)) > rank(load<uint8_t>(pair + 1));
        store<uint8_t>(match.team(side) + kTeamOrder, firstRanksHigher ? 0 : 1);
        if (special(match::MatchRecord(context).slot(side))) store<uint8_t>(match.team(side) + kTeamOrder, 0);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09B0C4, hud_panel_redraw_slots, game::hud::panel_redraw_slots)
VS2_GAME_FUNCTION(0x0C09AAF8, hud_panel_update_meter, game::hud::panel_update_meter)
VS2_GAME_FUNCTION(0x0C09AD32, hud_panel_place_sprites, game::hud::panel_place_sprites)
VS2_GAME_FUNCTION(0x0C09AACE, hud_update_panel, game::hud::panel_update)
VS2_GAME_FUNCTION(0x0C09AA56, hud_panel_clear_slots, game::hud::panel_clear_slots)
VS2_GAME_FUNCTION(0x0C09C228, hud_panel_reset_meters, game::hud::panel_reset_meters)
VS2_GAME_FUNCTION(0x0C09ADE6, hud_panel_start, game::hud::panel_start)
