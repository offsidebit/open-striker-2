// The stadium whose stands are 54 sections in a row (models 25609..25632 around them). Like the other stand drawers
// (stand_sections.cpp, stand_pairs.cpp) it draws the fixed parts, stores the field of view's tangent in the object,
// then tests each section against the view - the results are words at 0C2E4508, 1 in view - and draws the models of
// those in view. The section models come from one of four tables, picked by the stadium mode (2 or not) and by a
// variant whose meaning is not known: bit 0x20 of either of two words of the controller's +12 record, unless the
// word at 0C2855CC is set.
//
// Register protocol: a bank-aware liveness pass over the callees shows no front-bank float input besides the fr4/fr5
// arguments of stadium_section_visible; stadium_draw_goals_if_visible reads fr12, which this routine never writes
// (it is its caller's), and the HUD marker pairs reach gbr through gfx_flush_dirty_state, passed through untouched.
#include <cstdint>

#include "abi.h"
#include "stadium/stadium_state.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"
#include "sh4ctx.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kShowMessage63e5 = 0x0C0FAB10;  // hud_show_msg_63e5()
constexpr uint32_t kDrawMarker = 0x0C0F9EAC;       // stadium_draw_section_marker_lines()
constexpr uint32_t kMarkerSecondPair = 0x0C08C792; // hud_marker_second_pair()
constexpr uint32_t kDrawGoals = 0x0C0F96A0;        // stadium_draw_goals_if_visible()
constexpr uint32_t kMarkerFirstPair = 0x0C08C760;  // hud_marker_first_pair()
constexpr uint32_t kModeFlags = 0x0C1147B0;        // gfx_get_mode_flags()
constexpr uint32_t kTanHalfAngle = 0x0C0F9320;     // math_tan_half_angle(flags) -> float
constexpr uint32_t kMatrixBlock = 0x0C11442C;      // gfx_get_matrix_block()
constexpr uint32_t kFocal = 0x0C1147B6;            // camera_get_focal() -> float
constexpr uint32_t kSectionVisible = 0x0C0F9336;   // stadium_section_visible(spheres, matrices, tan, focal)
constexpr uint32_t kDrawSavedModel = 0x0C11462A;   // model_draw_index_saved_mtx(id)
constexpr uint32_t kDrawBoardNumbers = 0x0C0FAF06; // stadium_board_draw_numbers_models_25540()

constexpr uint32_t kSections = 54;
constexpr uint32_t kSectionAngles = 0x0C16E928;    // s16, 30 angles repeated around the ring
constexpr int32_t kAngleCount = 30;
constexpr uint32_t kSectionSpheres = 0x0C1704D4;   // u32 per section: sphere list
// s16 model per section: [variant][stadium mode 2].
constexpr uint32_t kSectionModels[2][2] = {{0x0C1705AC, 0x0C170618}, {0x0C170684, 0x0C1706F0}};
constexpr uint32_t kExtraModels = 0x0C1707EC;      // (model, section word) pairs
constexpr uint32_t kExtraModelCount = 20;
constexpr uint32_t kVariantOverride = 0x0C2855CC;  // u32: nonzero keeps the plain variant

constexpr uint32_t kCtxCamera = 28, kCtxVariant = 12, kCtxStadium = 36, kCtxState = 52;
constexpr uint32_t kCameraEyeX = 0, kCameraEyeZ = 8, kCameraTargetX = 24, kCameraTargetZ = 32;
constexpr uint32_t kVariantWordA = 100, kVariantWordB = 64;   // words of the controller's +12 record
constexpr uint32_t kVariantBit = 0x20;
constexpr uint32_t kStadiumMode = 2;               // u8 in the controller's +36 record
constexpr uint32_t kStateSub = 16;                 // s16
constexpr uint32_t kStateParity = 44;              // u32, bit 0 picks the sections re-tested
constexpr int16_t kSubAlternating = 2;
constexpr uint32_t kObjectViewTan = 16;            // object: float, tan of half the field of view
constexpr int32_t kHeadingOffset = 18432;
constexpr int32_t kViewSpan = 36864;
constexpr int32_t kInView = 1;

constexpr uint32_t kFrameBytes = 6 * 4 + 4 + 28;   // r8..r13, pr and 28 bytes of locals

// The section-in-view flags (stadium_state.h).
void set_flag(uint32_t word, int32_t value) { section_flags("stadium_draw_visible_sections_25610").set(word, value); }
bool flag_set(uint32_t word) { return section_flags("stadium_draw_visible_sections_25610").in_view(word); }
void draw_saved(int32_t model) { call_game(kDrawSavedModel, static_cast<uint32_t>(model)); }

// The camera's heading (eye to target, through the controller's angle routine) plus the stadium's offset, 16 bits.
uint16_t view_heading(ContextPointer context) {
    const uint32_t camera = load<uint32_t>(context.address + kCtxCamera);
    const float dz = load<float>(camera + kCameraTargetZ) - load<float>(camera + kCameraEyeZ);
    const float dx = load<float>(camera + kCameraTargetX) - load<float>(camera + kCameraEyeX);
    g_cpu.fr.f[3] = load<float>(camera + kCameraEyeX);   // the original leaves the camera's x there at the call
    return static_cast<uint16_t>(static_cast<int16_t>(context_angle(context, dx, dz)) + kHeadingOffset);
}

// The section test: its word is cleared first, then set when the heading lies within the section's span (the
// angles repeat every 30 sections) and its spheres pass the view test; the matrix block stays pushed while the
// focal length is asked for.
void test_section(uint32_t object, uint16_t heading, uint32_t section) {
    set_flag(section, 0);
    const int16_t angle = load<int16_t>(kSectionAngles + 2 * game_mod(static_cast<int32_t>(section), kAngleCount));
    if (static_cast<uint16_t>(static_cast<int16_t>(heading) - angle) >= kViewSpan) return;
    const uint32_t matrices = call_game<uint32_t>(kMatrixBlock);
    float focal;
    {
        PushedWords pushed{matrices};
        focal = call_game<float>(kFocal);
    }
    const uint32_t spheres = load<uint32_t>(kSectionSpheres + 4 * section);
    if (call_game<int32_t>(kSectionVisible, spheres, matrices, load<float>(object + kObjectViewTan), focal) == kInView)
        set_flag(section, kInView);
}

// Models drawn after the sections, by the section word that shows them; the pairs come in both stadium modes.
struct RingModels {
    uint32_t word;
    int16_t models[2];       // stadium mode other than 2
    int16_t modelsMode2[2];  // stadium mode 2; 0 = none
};
constexpr RingModels kRingModels[] = {
    {24, {25617, 25620}, {25617, 25618}}, {25, {25621, 25624}, {25621, 25622}}, {26, {25625, 25628}, {25625, 25626}},
    {27, {25629, 25632}, {25629, 25630}}, {5, {25613, 0}, {25614, 0}},          {35, {25609, 0}, {25610, 0}},
    {11, {25615, 0}, {25616, 0}},         {41, {25611, 0}, {25612, 0}},
};

}  // namespace

// stadium_draw_visible_sections_25610(object): the 54 sections in order. While the match sub-state is 2 only the
// sections whose parity matches bit 0 of the state's +44 word are re-tested; the others keep their previous words.
// Then the ring models by section word, the board numbers when word 36 or 48 is in view, and 20 more models by
// section word.
void draw_visible_sections_b(uint32_t object, ContextPointer context) {
    math::require_single_moves("stadium_draw_visible_sections_25610 entered with FPSCR.SZ=1");
    GuestFrame frame(kFrameBytes);
    const uint16_t heading = view_heading(context);
    const uint32_t stadiumMode = load<uint8_t>(load<uint32_t>(context.address + kCtxStadium) + kStadiumMode);

    call_game(kShowMessage63e5);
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

    const uint32_t parity = load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateParity) & 1;
    bool variant = false;
    if (load<uint32_t>(kVariantOverride) == 0) {
        const uint32_t record = load<uint32_t>(context.address + kCtxVariant);
        variant = ((load<uint32_t>(record + kVariantWordB) | load<uint32_t>(record + kVariantWordA)) & kVariantBit) ==
                  kVariantBit;
    }
    const bool mode2 = stadiumMode == 2;
    const uint32_t models = kSectionModels[variant ? 1 : 0][mode2 ? 1 : 0];

    for (uint32_t section = 0; section < kSections; ++section) {
        const bool retest = (section & 1) == parity ||
                            load<int16_t>(load<uint32_t>(context.address + kCtxState) + kStateSub) != kSubAlternating;
        if (retest) test_section(object, heading, section);
        if (flag_set(section)) draw_saved(load<int16_t>(models + 2 * section));
    }

    for (const RingModels& ring : kRingModels) {
        if (!flag_set(ring.word)) continue;
        const int16_t* pair = mode2 ? ring.modelsMode2 : ring.models;
        draw_saved(pair[0]);
        if (pair[1] != 0) draw_saved(pair[1]);
    }

    if (flag_set(36) || flag_set(48)) call_game(kDrawBoardNumbers);
    for (uint32_t i = 0; i < kExtraModelCount; ++i) {
        const uint32_t entry = kExtraModels + 8 * i;
        if (flag_set(load<uint32_t>(entry + 4))) call_game(kDrawSavedModel, load<uint32_t>(entry));
    }
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FAB4C, stadium_draw_visible_sections_25610, game::stadium::draw_visible_sections_b)
