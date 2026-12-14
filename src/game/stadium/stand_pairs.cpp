// The stadium whose stands are two layers of eight sections. Like the other stand drawers (stand_sections.cpp) it
// first draws the fixed parts and stores the field of view's tangent in the object, then tests each section against
// the view and draws the models of those in view; the results are words at 0C2E4508 (1 in view): layer 0 at words
// 0..7, layer 1 at words 8..15. A list of models picked by pairs of those words follows, with a variant per stadium
// mode (2 or not).
//
// Register protocol. Every model drawn "rotated" gets an XMTRX that is a half-turn rotation about y alone, built in
// place (set_rotation_y); the others use model_draw_index_saved_mtx, which reloads its own matrix. A bank-aware
// liveness pass over the callees (the HUD marker pairs, the message and marker drawers, the goal drawer, the model
// drawers, stadium_section_visible and hud_update_scoreboard) shows no front-bank float input besides the fr4/fr5
// arguments passed here: what reg_liveness reports as their fr0..fr10 inputs are XMTRX stores and loads done between
// bank swaps. The HUD marker pairs reach gbr through gfx_flush_dirty_state; gbr is only passed through.
#include <cstdint>

#include "abi.h"
#include "stadium/stadium_state.h"
#include "guest.h"
#include "math/current_matrix.h"
#include "stadium/heading_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kShowMessage6514 = 0x0C0F9F14;  // hud_show_msg_6514()
constexpr uint32_t kDrawMarker = 0x0C0F9EAC;       // stadium_draw_section_marker_lines()
constexpr uint32_t kMarkerSecondPair = 0x0C08C792; // hud_marker_second_pair()
constexpr uint32_t kDrawGoals = 0x0C0F96A0;        // stadium_draw_goals_if_visible()
constexpr uint32_t kMarkerFirstPair = 0x0C08C760;  // hud_marker_first_pair()
constexpr uint32_t kModeFlags = 0x0C1147B0;        // gfx_get_mode_flags()
constexpr uint32_t kTanHalfAngle = 0x0C0F9320;     // math_tan_half_angle(flags) -> float
constexpr uint32_t kMatrixBlock = 0x0C11442C;      // gfx_get_matrix_block()
constexpr uint32_t kFocal = 0x0C1147B6;            // camera_get_focal() -> float
constexpr uint32_t kSectionVisible = 0x0C0F9336;   // stadium_section_visible(spheres, matrices, tan, focal)
constexpr uint32_t kDrawModel = 0x0C1145A6;        // model_draw_index_unit(id): with the current matrix
constexpr uint32_t kDrawSavedModel = 0x0C11462A;   // model_draw_index_saved_mtx(id)
constexpr uint32_t kUpdateScoreboard = 0x0C0FA87A; // hud_update_scoreboard()

constexpr uint32_t kSections = 8, kLayerWords = 8;
constexpr uint32_t kLayerAngles[] = {0x0C16E908, 0x0C16E918};    // s16 per section
constexpr uint32_t kLayerSpheres[] = {0x0C16EF54, 0x0C16F374};   // u32 per section: sphere list
constexpr uint32_t kLayerModels[] = {0x0C16EF74, 0x0C16F394};    // s16 per section
constexpr uint32_t kExtraModels = 0x0C16F3D4;      // 4 (model, section word) pairs
constexpr uint32_t kExtraModelCount = 4;

constexpr uint32_t kCtxCamera = 28, kCtxStadium = 36, kCtxState = 52;
constexpr uint32_t kCameraEyeX = 0, kCameraEyeZ = 8, kCameraTargetX = 24, kCameraTargetZ = 32;
constexpr uint32_t kStadiumMode = 2;               // u8 in the context's +36 record
constexpr uint32_t kStateSub = 16;                 // s16
constexpr uint32_t kStateParity = 44;              // u32, bit 0 picks the sections re-tested
constexpr int16_t kSubAlternating = 2;
constexpr uint32_t kObjectViewTan = 16;            // object: float, tan of half the field of view
constexpr int32_t kHeadingOffset = 51200;
constexpr uint32_t kViewSpan = 36864;
constexpr uint32_t kHalfTurn = 32768;
constexpr int32_t kInView = 1;

constexpr uint32_t kFrameBytes = 6 * 4 + 4 + 20;   // r8..r13, pr and 20 bytes of locals

// The section-in-view flags (stadium_state.h).
void set_flag(uint32_t word, int32_t value) { section_flags("stadium_draw_visible_sections_25862").set(word, value); }
bool flag_set(uint32_t word) { return section_flags("stadium_draw_visible_sections_25862").in_view(word); }

void draw_saved(int16_t model) { call_game(kDrawSavedModel, static_cast<uint32_t>(static_cast<int32_t>(model))); }
void draw_rotated(int16_t model) {
    set_rotation_y(kHalfTurn);
    call_game(kDrawModel, static_cast<uint32_t>(static_cast<int32_t>(model)));
}

// The camera's heading (eye to target, through the context's angle routine) plus the stadium's offset, 16 bits.
uint16_t view_heading(ContextPointer context) {
    const uint32_t camera = load<uint32_t>(context.address + kCtxCamera);
    const float dz = load<float>(camera + kCameraTargetZ) - load<float>(camera + kCameraEyeZ);
    const float dx = load<float>(camera + kCameraTargetX) - load<float>(camera + kCameraEyeX);
    return static_cast<uint16_t>(static_cast<int16_t>(context_angle(context, dx, dz)) + kHeadingOffset);
}

// The section test: the heading within the section's span, then its spheres against the view (the matrix block
// stays pushed while the focal length is asked for). Stores the result word.
void test_section(uint32_t object, uint16_t heading, uint32_t layer, uint32_t section) {
    const int16_t angle = load<int16_t>(kLayerAngles[layer] + 2 * section);
    bool inView = false;
    if (static_cast<uint16_t>(static_cast<int16_t>(heading) - angle) < kViewSpan) {
        const uint32_t matrices = call_game<uint32_t>(kMatrixBlock);
        float focal;
        {
            PushedWords pushed{matrices};
            focal = call_game<float>(kFocal);
        }
        const float tangent = load<float>(object + kObjectViewTan);
        inView = call_game<int32_t>(kSectionVisible, load<uint32_t>(kLayerSpheres[layer] + 4 * section), matrices,
                                    tangent, focal) == kInView;
    }
    set_flag(kLayerWords * layer + section, inView ? 1 : 0);
}

// The models after the sections: each is drawn when the first of its section words (or the second, when there is
// one) is in view; the model depends on the stadium mode.
struct PairedModel {
    int8_t first, second;    // section words; -1: none
    int16_t model, modelMode2;
    bool rotated;
};
constexpr PairedModel kPairedModels[] = {
    {8, 0, 25878, 25879, false},  {9, -1, 25881, 25882, false},  {10, -1, 25884, 25885, false},
    {11, 3, 25887, 25888, false}, {13, -1, 25893, 25894, false}, {14, -1, 25896, 25897, false},
    {12, 4, 25878, 25879, true},  {15, 7, 25887, 25888, true},   {1, -1, 25862, 25863, false},
    {2, -1, 25865, 25866, false}, {5, -1, 25862, 25863, true},   {6, -1, 25865, 25866, true},
};

}  // namespace

// stadium_draw_visible_sections_25862(object): sections 7 down to 0, layer 0 then layer 1. While the match sub-state is
// 2 only the sections whose parity matches bit 0 of the state's +44 word are re-tested; the others keep their
// previous words. Layer-0 sections 4..7 and layer-1 sections 4 and 7 are drawn rotated by half a turn. After the
// paired models, the scoreboard is updated when word 9 or 10 is in view, and four more models are drawn by section.
void draw_visible_sections_a(uint32_t object, ContextPointer context) {
    math::require_single_moves("stadium_draw_visible_sections_25862 entered with FPSCR.SZ=1");
    GuestFrame frame(kFrameBytes);
    const uint16_t heading = view_heading(context);
    const uint32_t stadiumMode = load<uint8_t>(load<uint32_t>(context.address + kCtxStadium) + kStadiumMode);

    call_game(kShowMessage6514);
    call_game(kDrawMarker);
    call_game(kMarkerSecondPair);
    call_game(kDrawGoals);
    call_game(kMarkerFirstPair);
    float tangent;
    {
        PushedWords pushed{object + kObjectViewTan};
        tangent = call_game<float>(kTanHalfAngle, call_game<uint32_t>(kModeFlags));
    }
    store<float>(object + kObjectViewTan, tangent);

    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t parity = load<uint32_t>(state + kStateParity) & 1;
    for (int32_t index = kSections - 1; index >= 0; --index) {
        const uint32_t section = static_cast<uint32_t>(index);
        const bool retest = (section & 1) == parity ||
                            load<int16_t>(load<uint32_t>(context.address + kCtxState) + kStateSub) != kSubAlternating;
        if (retest) {
            test_section(object, heading, 0, section);
            test_section(object, heading, 1, section);
        }
        if (flag_set(section)) {
            const int16_t model = load<int16_t>(kLayerModels[0] + 2 * section);
            if (section < 4)
                draw_saved(model);
            else
                draw_rotated(model);
        }
        if (flag_set(kLayerWords + section)) {
            const int16_t model = load<int16_t>(kLayerModels[1] + 2 * section);
            if (section == 4 || section == 7)
                draw_rotated(model);
            else
                draw_saved(model);
        }
    }

    const bool mode2 = stadiumMode == 2;
    for (const PairedModel& paired : kPairedModels) {
        const bool inView = flag_set(static_cast<uint32_t>(paired.first)) ||
                            (paired.second >= 0 && flag_set(static_cast<uint32_t>(paired.second)));
        if (!inView) continue;
        const int16_t model = mode2 ? paired.modelMode2 : paired.model;
        if (paired.rotated)
            draw_rotated(model);
        else
            draw_saved(model);
    }

    if (flag_set(9) || flag_set(10)) call_game(kUpdateScoreboard);
    for (uint32_t i = 0; i < kExtraModelCount; ++i) {
        const uint32_t entry = kExtraModels + 8 * i;
        if (flag_set(load<uint32_t>(entry + 4))) call_game(kDrawSavedModel, load<uint32_t>(entry));
    }
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F9F68, stadium_draw_visible_sections_25862, game::stadium::draw_visible_sections_a)
