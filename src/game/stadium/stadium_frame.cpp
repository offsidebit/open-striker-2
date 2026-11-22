// The stadium's part of the match frame: the stadium object's models, the AI
// slots, the HUD marker pairs, the particle and effect passes, and the stand
// sections that are in view.
//
// The stadium record (the match controller's +0x20) starts with the stadium
// kind byte. Kinds 0..3 have their own stands, each section drawn by its own
// routine; kinds 4 and up share one routine that takes the section's three
// model ids from a per-kind table. Which sections are in view was worked out
// earlier in the frame and kept as words at 0C2E4508 (1 = in view; see
// stand_sections.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::stadium {
namespace {

// Game functions called from here.
constexpr uint32_t kDrawObjectModels = 0x0C0F99DA;     // stadium_draw_object_models(stadium)
constexpr uint32_t kMarkerFirstPair = 0x0C08C760;      // hud_marker_first_pair()
constexpr uint32_t kMarkerThirdPair = 0x0C08C7D2;      // hud_marker_third_pair()
constexpr uint32_t kUpdateAiSlots = 0x0C08EF70;        // ai_update_all_slots()
constexpr uint32_t kTickAiSlots = 0x0C08F01A;          // ai_tick_slots()
constexpr uint32_t kDrawParticles = 0x0C0959C8;        // effect_draw_particle_pool()
constexpr uint32_t kStepEffects = 0x0C091AEC;          // effect_table_frame_step()
constexpr uint32_t kDrawEffects = 0x0C0929E4;          // effect_frame_draw_all()

// Per-section draw routines, all taking the section index.
constexpr uint32_t kDrawSectionKind0 = 0x0C0FA518;        // stadium_draw_section_kind0
constexpr uint32_t kDrawSectionKind0Upper = 0x0C0FA5C2;   // stadium_draw_section_kind0_upper
constexpr uint32_t kDrawSectionKind1 = 0x0C0FAE80;        // stadium_draw_section_kind1
constexpr uint32_t kDrawSectionKind2 = 0x0C0FB554;        // stadium_draw_section_kind2
constexpr uint32_t kDrawSectionKind2Middle = 0x0C0FB5DA;  // stadium_draw_section_kind2_middle
constexpr uint32_t kDrawSectionKind2Upper = 0x0C0FB662;   // stadium_draw_section_kind2_upper
constexpr uint32_t kDrawSectionKind3 = 0x0C0FBA04;        // stadium_draw_section_kind3
constexpr uint32_t kDrawSectionModels = 0x0C0FCDF4;       // stadium_draw_object_trio_param(section, models)

constexpr uint32_t kSectionInView = 0x0C2E4508;        // u32 per section: 1 in view
constexpr int32_t kInView = 1;

// Match controller fields.
constexpr uint32_t kViewRecord = 0x24;                 // record whose byte +2 picks the marker pair
constexpr uint32_t kViewMarkerMode = 2;
constexpr uint8_t kViewMarkerThird = 2;
constexpr uint32_t kMatchState = 0x34;
constexpr uint32_t kStatePhase = 4;                    // s16
constexpr uint32_t kStateScene = 10;                   // s16
constexpr int16_t kPhaseNoParticles = 1;
constexpr int16_t kSceneNoStands = 3;

bool in_view(int32_t section) { return load<int32_t>(kSectionInView + 4 * static_cast<uint32_t>(section)) == kInView; }

}  // namespace

// stadium_frame_dispatch: the stadium pass of one match frame. `full` is 1
// for the frame that also updates the AI slots and draws the effects.
//
// The stadium object is drawn first, then (for a full frame) the third
// marker pair and the AI slot update, the first marker pair, and the particle
// pool outside match phase 1. In scene 3 nothing else is drawn but the third
// marker pair. Otherwise the stands of the stadium kind are drawn - each kind
// first draws a marker pair (the third when the view record's byte +2 is 2,
// else the first), steps the effect table and draws the first pair again -
// followed by the effects on a full frame, the AI slot tick and the third
// marker pair. Kind 12 neither steps the effect table nor draws the effects
// or ticks the AI slots.
void frame_dispatch(ContextPointer context, uint32_t stadium, uint32_t full) {
    constexpr uint32_t kFrameBytes = 36;               // six saved registers, pr and two words of locals
    constexpr uint8_t kKindTableFirst = 4;              // kinds from here use the model tables
    constexpr uint8_t kKindNoEffects = 12;
    constexpr uint32_t kKindSectionCounts = 0x0C17AA7E;  // s8 per kind from 4
    constexpr uint32_t kKindSectionModels = 0x0C19A248;  // per kind from 4: three s16 model ids per section
    constexpr uint32_t kSectionModelBytes = 6;
    constexpr int16_t kNoModel = -1;
    // Extra models drawn over some sections of kinds 5 and 6.
    constexpr uint32_t kKind5ExtraModels = 0x0C173F64, kKind6ExtraModels = 0x0C174966;
    constexpr uint32_t kKind5 = 1, kKind6 = 2;           // counted from kind 4

    GuestFrame frame(kFrameBytes);
    const auto match_state = [&] { return load<uint32_t>(context.address + kMatchState); };
    const auto kind = [&] { return load<uint8_t>(stadium); };
    const bool fullFrame = full == 1;

    call_game(kDrawObjectModels, stadium, full);
    if (fullFrame) {
        call_game(kMarkerThirdPair);
        call_game(kUpdateAiSlots);
    }
    call_game(kMarkerFirstPair);
    if (load<int16_t>(match_state() + kStatePhase) != kPhaseNoParticles) call_game(kDrawParticles);
    if (load<int16_t>(match_state() + kStateScene) == kSceneNoStands) {
        call_game(kMarkerThirdPair);
        return;
    }

    const auto draw_marker_pair = [&] {
        const uint32_t view = load<uint32_t>(context.address + kViewRecord);
        call_game(load<uint8_t>(view + kViewMarkerMode) == kViewMarkerThird ? kMarkerThirdPair : kMarkerFirstPair);
    };
    const auto draw_markers_and_step_effects = [&] {
        draw_marker_pair();
        call_game(kStepEffects);
        call_game(kMarkerFirstPair);
    };

    switch (kind()) {
        case 1:
            draw_markers_and_step_effects();
            for (int32_t section = 23; section >= 0; --section) {
                if (in_view(section)) call_game(kDrawSectionKind1, static_cast<uint32_t>(section));
            }
            if (fullFrame) call_game(kDrawEffects);
            break;
        case 3:
            draw_markers_and_step_effects();
            for (int32_t section = 15; section >= 0; --section) {
                if (in_view(section)) call_game(kDrawSectionKind3, static_cast<uint32_t>(section));
            }
            if (fullFrame) call_game(kDrawEffects);
            break;
        case 0:
            // Two layers of 8 sections.
            draw_markers_and_step_effects();
            for (int32_t section = 7; section >= 0; --section) {
                if (in_view(section)) call_game(kDrawSectionKind0, static_cast<uint32_t>(section));
                if (in_view(section + 8)) call_game(kDrawSectionKind0Upper, static_cast<uint32_t>(section));
            }
            if (fullFrame) call_game(kDrawEffects);
            break;
        case 2:
            // Three layers of 16 sections; sections 1, 6, 9 and 14 have no upper layer.
            draw_markers_and_step_effects();
            for (int32_t section = 15; section >= 0; --section) {
                if (in_view(section)) call_game(kDrawSectionKind2, static_cast<uint32_t>(section));
                if (in_view(section + 16)) call_game(kDrawSectionKind2Middle, static_cast<uint32_t>(section));
                if (in_view(section + 32) && section != 1 && section != 6 && section != 9 && section != 14) {
                    call_game(kDrawSectionKind2Upper, static_cast<uint32_t>(section));
                }
            }
            if (fullFrame) call_game(kDrawEffects);
            break;
        default: {
            draw_marker_pair();
            if (kind() != kKindNoEffects) call_game(kStepEffects);
            call_game(kMarkerFirstPair);

            const uint32_t kindIndex = kind() - kKindTableFirst;
            const int32_t sections = load<int8_t>(kKindSectionCounts + kindIndex);
            const uint32_t models = load<uint32_t>(kKindSectionModels + 4 * kindIndex);
            for (int32_t section = 0; section < sections; ++section) {
                if (!in_view(section)) continue;
                const uint32_t index = static_cast<uint32_t>(section);
                if (load<int16_t>(models + kSectionModelBytes * index) == kNoModel) continue;
                call_game(kDrawSectionModels, index, models);
                if (section == 2 || section == 7) {
                    if (kindIndex == kKind5) {
                        call_game(kDrawSectionModels, index, kKind5ExtraModels);
                    } else if (kindIndex == kKind6) {
                        call_game(kDrawSectionModels, index, kKind6ExtraModels);
                    }
                }
                if (section == 14 && kindIndex == kKind6) call_game(kDrawSectionModels, index, kKind6ExtraModels);
            }
            if (kind() == kKindNoEffects) {
                call_game(kMarkerThirdPair);
                return;
            }
            if (fullFrame) call_game(kDrawEffects);
            break;
        }
    }
    call_game(kTickAiSlots);
    call_game(kMarkerThirdPair);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FD132, stadium_frame_dispatch, game::stadium::frame_dispatch)
