// The stadium's stand sections: each frame the stadium object's draw routine tests the sections of its stands
// against the view and draws the models of those in view.
//
// A section is in view when the camera's heading, less the section's own angle (both 16-bit binary angles), lies
// within 36864 units (a little over half a turn) and its bounding spheres pass stadium_section_visible. The camera
// heading is the atan2 of the camera's look direction (target at +24 minus position at +0 of the controller's +28
// record), through the function the controller keeps at +0 (math_atan2_fixed, stored by game_main_loop), plus a
// fixed offset that differs per stadium. While the match sub-state (+16 of the match state) is 2, only the
// sections whose parity matches bit 0 of the match state's +44 word are re-tested each frame; the others keep their
// previous result. The results are kept as words (1 in view, 0 not) at 0C2E4508: for the 16-section stands three
// layers of 16 words (+0, +64, +128); other stadiums index the words directly.
//
// Before testing, every routine draws the stadium's fixed parts (marker, culling, the two HUD marker pairs) and
// stores the tangent of half the field of view (from the graphics mode word) at +16 of the object, where the
// visibility test takes it.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawModel = 0x0C11462A;        // model_draw_index_saved_mtx(model)
constexpr uint32_t kDrawMarker = 0x0C0F9EAC;       // stadium_draw_section_marker_lines()
constexpr uint32_t kMarkerSecondPair = 0x0C08C792; // hud_marker_second_pair()
constexpr uint32_t kCullSections = 0x0C0F96A0;     // stadium_draw_goals_if_visible()
constexpr uint32_t kMarkerFirstPair = 0x0C08C760;  // hud_marker_first_pair()
constexpr uint32_t kModeFlags = 0x0C1147B0;        // gfx_get_mode_flags()
constexpr uint32_t kTanHalfAngle = 0x0C0F9320;     // math_tan_half_angle(angle)
constexpr uint32_t kMatrixBlock = 0x0C11442C;      // gfx_get_matrix_block()
constexpr uint32_t kFocal = 0x0C1147B6;            // camera_get_focal()
constexpr uint32_t kSectionVisible = 0x0C0F9336;   // stadium_section_visible(spheres, matrices, tan, focal)

constexpr uint32_t kSectionFlags = 0x0C2E4508;     // u32 per section: 1 in view

constexpr uint32_t kCamera = 28;                   // controller: camera record
constexpr uint32_t kCameraPosition = 0, kCameraTarget = 24;
constexpr uint32_t kStadiumRecord = 36;            // controller: record whose byte +2 is the stadium mode
constexpr uint32_t kStadiumMode = 2;
constexpr uint32_t kObjectViewTan = 16;            // object: float, tan of half the field of view

constexpr uint32_t kStateParity = 44;              // match state: u32, bit 0 picks the sections re-tested
constexpr uint32_t kStateSub = 16;                 // match state: s16
constexpr int16_t kSubAlternating = 2;

constexpr uint32_t kViewSpan = 36864;
constexpr int32_t kInView = 1;

uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + 0x34); }

uint32_t flag_at(uint32_t index) { return kSectionFlags + 4 * index; }

bool flag_set(uint32_t index) { return load<int32_t>(flag_at(index)) == kInView; }

void draw_model(int32_t model) { call_game(kDrawModel, model); }

// The camera's heading plus `offset`, as a 16-bit angle.
uint16_t view_heading(ContextPointer context, int32_t offset) {
    const uint32_t camera = load<uint32_t>(context.address + kCamera);
    const float dz = load<float>(camera + kCameraTarget + 8) - load<float>(camera + kCameraPosition + 8);
    const float dx = load<float>(camera + kCameraTarget) - load<float>(camera + kCameraPosition);
    // The original leaves the camera's x in fr3 at the call.
    g_cpu.fr.f[3] = load<float>(camera + kCameraPosition);
    const int32_t angle = context_angle(context.address, dx, dz);
    return static_cast<uint16_t>(static_cast<int16_t>(angle) + offset);
}

// The fixed parts drawn before the sections, then the field of view's tangent stored in the object. When
// `pushObjectWord` is set the original keeps the address of that float pushed while it asks for it.
void draw_fixed_parts_and_view(uint32_t object, bool pushObjectWord) {
    call_game(kDrawMarker);
    call_game(kMarkerSecondPair);
    call_game(kCullSections);
    call_game(kMarkerFirstPair);
    float tangent;
    if (pushObjectWord) {
        PushedWords pushed{object + kObjectViewTan};
        tangent = call_game<float>(kTanHalfAngle, call_game<uint32_t>(kModeFlags));
    } else {
        tangent = call_game<float>(kTanHalfAngle, call_game<uint32_t>(kModeFlags));
    }
    store<float>(object + kObjectViewTan, tangent);
}

// Whether this frame re-tests section `index` (see the file comment).
bool retest(ContextPointer context, uint32_t index, uint32_t parity) {
    return (index & 1) == parity || load<int16_t>(match_state(context) + kStateSub) != kSubAlternating;
}

bool heading_within(uint16_t heading, int16_t angle) {
    return static_cast<uint16_t>(static_cast<int16_t>(heading) - angle) < kViewSpan;
}

// The sphere test; the matrix block stays pushed while the focal length is asked for.
bool spheres_visible(uint32_t object, uint32_t spheres) {
    const uint32_t matrices = call_game<uint32_t>(kMatrixBlock);
    float focal;
    {
        PushedWords pushed{matrices};
        focal = call_game<float>(kFocal);
    }
    return call_game<int32_t>(kSectionVisible, spheres, matrices, load<float>(object + kObjectViewTan), focal) ==
           kInView;
}

// One section of a 16-section stand layer: its angle, its sphere list and the model drawn when it is in view.
struct StandLayer {
    uint32_t angles;     // s16 per section
    uint32_t spheres;    // u32 per section
    uint32_t models;     // s16 per section
};
constexpr uint32_t kStandSections = 16, kLayerWords = 16;
constexpr StandLayer kStandLayers[] = {
    {0x0C16E964, 0x0C17184C, 0x0C1718AC},
    {0x0C16E984, 0x0C17128C, 0x0C1712CC},
    {0x0C16E9A4, 0x0C170D0C, 0x0C170D4C},
};

void test_stand_section(uint32_t object, uint16_t heading, uint32_t layer, uint32_t section) {
    const StandLayer& stand = kStandLayers[layer];
    const bool inView = heading_within(heading, load<int16_t>(stand.angles + 2 * section)) &&
                        spheres_visible(object, load<uint32_t>(stand.spheres + 4 * section));
    store<int32_t>(flag_at(kLayerWords * layer + section), inView ? 1 : 0);
}

void draw_stand_section(uint32_t layer, uint32_t section) {
    if (flag_set(kLayerWords * layer + section)) draw_model(load<int16_t>(kStandLayers[layer].models + 2 * section));
}

// Models drawn after the loop for sections 1, 6, 9 and 14 of a layer.
void draw_layer_extras(uint32_t layer, const int32_t (&models)[4]) {
    constexpr uint32_t kSections[] = {1, 6, 9, 14};
    for (uint32_t i = 0; i < 4; ++i) {
        if (flag_set(kLayerWords * layer + kSections[i])) draw_model(models[i]);
    }
}

// A table of (model, section word) pairs: each model is drawn when its section is in view (or, where
// `kAlwaysSection` is allowed, always).
void draw_section_models(uint32_t table, uint32_t count, bool allowAlways) {
    constexpr uint32_t kAlwaysSection = 99;
    for (uint32_t entry = table; count != 0; --count, entry += 8) {
        const uint32_t section = load<uint32_t>(entry + 4);
        if (flag_set(section) || (allowAlways && section == kAlwaysSection)) {
            call_game(kDrawModel, load<uint32_t>(entry));
        }
    }
}

}  // namespace

// stadium_draw_stand_sections: the stadium with three-layer stands of 16 sections. Sections are visited from 15 down to 0; for
// each, the layers are tested (when re-tested) and then the models of the layers in view are drawn, plus the
// section's model of the stadium mode's row (0C17198C, 16 per mode) when layer 0 is in view. In camera modes 2 and 3
// (the camera record's byte +176) only layers 0 and 1 are used and layer 2 is cleared when re-tested. Then extra
// models for sections 1, 6, 9, 14 of layer 1 (and of layer 2, outside camera modes 2 and 3), stadium_board_draw_timer_numbers when
// section 7 or 8 of layer 1 or 2 is in view, and the 20 models of the table at 0C1719EC.
void draw_stand_sections(ContextPointer context, uint32_t object) {
    constexpr int32_t kHeadingOffset = 51200;
    constexpr uint32_t kCameraMode = 176;  // camera record: u8
    constexpr uint32_t kModeRows = 0x0C17198C;  // s16[16] per stadium mode
    constexpr uint32_t kShowMessage64b3 = 0x0C0FAFEC;  // hud_show_msg_64b3()
    constexpr uint32_t kMiddleSectionsInView = 0x0C0FB700;  // stadium_board_draw_timer_numbers()
    constexpr uint32_t kSectionModels = 0x0C1719EC;  // 20 (model, section word) pairs
    constexpr int32_t kLayer1Extras[] = {25782, 25789, 25794, 25801};
    constexpr int32_t kLayer2Extras[] = {25828, 25835, 25840, 25847};

    // Saved r8..r13, pr and 32 bytes of locals.
    GuestFrame frame(60);
    const uint16_t heading = view_heading(context, kHeadingOffset);
    const uint32_t stadiumMode = load<uint8_t>(load<uint32_t>(context.address + kStadiumRecord) + kStadiumMode);
    const uint32_t cameraMode = load<uint8_t>(load<uint32_t>(context.address + kCamera) + kCameraMode);
    call_game(kShowMessage64b3);
    draw_fixed_parts_and_view(object, true);
    const uint32_t parity = load<uint32_t>(match_state(context) + kStateParity) & 1;
    const uint32_t modeRow = kModeRows + 32 * stadiumMode;
    const bool twoLayers = cameraMode == 2 || cameraMode == 3;

    for (int32_t index = kStandSections - 1; index >= 0; --index) {
        const uint32_t section = static_cast<uint32_t>(index);
        if (retest(context, section, parity)) {
            test_stand_section(object, heading, 0, section);
            test_stand_section(object, heading, 1, section);
            if (twoLayers) {
                store<int32_t>(flag_at(2 * kLayerWords + section), 0);
            } else {
                test_stand_section(object, heading, 2, section);
            }
        }
        draw_stand_section(0, section);
        draw_stand_section(1, section);
        if (!twoLayers) draw_stand_section(2, section);
        if (flag_set(section)) draw_model(load<int16_t>(modeRow + 2 * section));
    }

    // The original tests the stadium mode for 2 here and runs the same code either way.
    draw_layer_extras(1, kLayer1Extras);
    if (!twoLayers) draw_layer_extras(2, kLayer2Extras);
    constexpr uint32_t kMiddleSections[] = {kLayerWords + 7, kLayerWords + 8, 2 * kLayerWords + 7, 2 * kLayerWords + 8};
    for (const uint32_t middle : kMiddleSections) {
        if (flag_set(middle)) {
            call_game(kMiddleSectionsInView);
            break;
        }
    }
    draw_section_models(kSectionModels, 20, true);
}

// stadium_draw_section_row: the stadium with one row of 35 sections (angles at 0C16E9C4, sphere lists from 0C17243C, models
// from 0C1724C8, or 0C17250E in stadium mode 2), visited upwards. A re-tested section is first cleared. Then
// stadium_board_draw_numbers_models_25635 when section 11 or 12 is in view, and the 20 models of the table at 0C1725B4.
void draw_section_row(ContextPointer context, uint32_t object) {
    constexpr int32_t kHeadingOffset = 18432;
    constexpr uint32_t kShowMessage6449 = 0x0C0FB810;  // hud_show_msg_6449()
    constexpr uint32_t kMiddleSectionsInView = 0x0C0FBAE0;  // stadium_board_draw_numbers_models_25635()
    constexpr uint32_t kSections = 35;
    constexpr uint32_t kAngles = 0x0C16E9C4, kSpheres = 0x0C17243C;
    constexpr uint32_t kModels = 0x0C1724C8, kModelsMode2 = 0x0C17250E;
    constexpr uint32_t kSectionModels = 0x0C1725B4;  // 20 (model, section word) pairs
    constexpr uint32_t kStadiumModeAlternate = 2;

    // Saved r8..r13, pr and 24 bytes of locals.
    GuestFrame frame(52);
    const uint16_t heading = view_heading(context, kHeadingOffset);
    const uint32_t stadiumMode = load<uint8_t>(load<uint32_t>(context.address + kStadiumRecord) + kStadiumMode);
    call_game(kShowMessage6449);
    draw_fixed_parts_and_view(object, true);
    const uint32_t parity = load<uint32_t>(match_state(context) + kStateParity) & 1;
    const uint32_t models = stadiumMode == kStadiumModeAlternate ? kModelsMode2 : kModels;

    for (uint32_t section = 0; section < kSections; ++section) {
        if (retest(context, section, parity)) {
            store<int32_t>(flag_at(section), 0);
            if (heading_within(heading, load<int16_t>(kAngles + 2 * section)) &&
                spheres_visible(object, load<uint32_t>(kSpheres + 4 * section))) {
                store<int32_t>(flag_at(section), kInView);
            }
        }
        if (flag_set(section)) draw_model(load<int16_t>(models + 2 * section));
    }

    if (flag_set(11) || flag_set(12)) call_game(kMiddleSectionsInView);
    draw_section_models(kSectionModels, 20, false);
}

// stadium_draw_kind_sections: the stadiums whose layout depends on the object's kind (4..12; the tables at 0C19A1xx/0C19A2xx
// hold one pointer per kind). The sections, as many as the kind's byte at 0C172654, are visited upwards; an angle of
// -1 (65535) is tested whatever the heading. The model lists depend on the stadium mode (2 or not). After the
// sections come a list of (model, section byte) pairs and a list of models drawn unconditionally (both ended by
// -1), the board texture scroll for kinds 5, 8 and 10, the kind's own routine (table 0C17AB00) and, for kind 5, ten
// more models by section.
void draw_kind_sections(ContextPointer context, uint32_t object) {
    constexpr int32_t kHeadingOffset = 51200;
    constexpr uint32_t kShowObjectMessage = 0x0C0FBE14;  // hud_show_object_message(object)
    constexpr uint32_t kScrollBoards = 0x0C0FBE5E;  // stadium_scroll_board_textures(object)
    constexpr uint32_t kFirstKind = 4;
    constexpr uint32_t kSectionCounts = 0x0C172654;  // s8 per kind
    constexpr uint32_t kSpheresByKind = 0x0C19A224, kAnglesByKind = 0x0C19A200;
    constexpr uint32_t kModelsByKind = 0x0C19A128, kModelsByKindMode2 = 0x0C19A14C;
    constexpr uint32_t kPairsByKind = 0x0C19A170, kPairsByKindMode2 = 0x0C19A194;
    constexpr uint32_t kFixedByKind = 0x0C19A1B8, kFixedByKindMode2 = 0x0C19A1DC;
    constexpr uint32_t kRoutineByKind = 0x0C17AB00;
    constexpr uint32_t kKind5Pairs = 0x0C173FB0, kKind5PairCount = 10;
    constexpr uint8_t kKindWithPairs = 5;
    constexpr uint32_t kStadiumModeAlternate = 2;
    constexpr int16_t kEndOfList = -1;
    constexpr uint16_t kAnyHeading = 0xFFFF;

    // Saved r8..r13, pr and 40 bytes of locals.
    GuestFrame frame(68);
    const uint32_t kindIndex = static_cast<uint32_t>(load<uint8_t>(object)) - kFirstKind;
    const uint32_t parity = load<uint32_t>(match_state(context) + kStateParity) & 1;
    const uint16_t heading = view_heading(context, kHeadingOffset);
    const uint32_t byKind = 4 * kindIndex;
    uint32_t spheres = load<uint32_t>(kSpheresByKind + byKind);
    const int32_t sections = load<int8_t>(kSectionCounts + kindIndex);
    uint32_t angles = load<uint32_t>(kAnglesByKind + byKind);
    const bool alternate =
        load<uint8_t>(load<uint32_t>(context.address + kStadiumRecord) + kStadiumMode) == kStadiumModeAlternate;
    uint32_t models = load<uint32_t>((alternate ? kModelsByKindMode2 : kModelsByKind) + byKind);
    uint32_t pairs = load<uint32_t>((alternate ? kPairsByKindMode2 : kPairsByKind) + byKind);
    uint32_t fixed = load<uint32_t>((alternate ? kFixedByKindMode2 : kFixedByKind) + byKind);
    call_game(kShowObjectMessage, object);
    draw_fixed_parts_and_view(object, false);

    for (int32_t index = 0; index < sections; ++index, spheres += 4, angles += 2, models += 2) {
        const uint32_t section = static_cast<uint32_t>(index);
        if (retest(context, section, parity)) {
            store<int32_t>(flag_at(section), 0);
            const int16_t angle = load<int16_t>(angles);
            if (heading_within(heading, angle) || static_cast<uint16_t>(angle) == kAnyHeading) {
                if (spheres_visible(object, load<uint32_t>(spheres))) store<int32_t>(flag_at(section), kInView);
            }
        }
        if (flag_set(section)) draw_model(load<int16_t>(models));
    }

    for (; load<int16_t>(pairs) != kEndOfList; pairs += 4) {
        if (flag_set(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pairs + 2))))) {
            draw_model(load<int16_t>(pairs));
        }
    }
    for (; load<int16_t>(fixed) != kEndOfList; fixed += 2) draw_model(load<int16_t>(fixed));
    if (kindIndex == 4 || kindIndex == 1 || kindIndex == 6) call_game(kScrollBoards, object);
    call_game(load<uint32_t>(kRoutineByKind + byKind), object);
    if (load<uint8_t>(object) == kKindWithPairs) {
        uint32_t pair = kKind5Pairs;
        for (uint32_t i = 0; i < kKind5PairCount; ++i, pair += 4) {
            if (flag_set(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(pair + 2))))) {
                draw_model(load<int16_t>(pair));
            }
        }
    }
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FB028, stadium_draw_stand_sections, game::stadium::draw_stand_sections)
VS2_GAME_FUNCTION(0x0C0FB88C, stadium_draw_section_row, game::stadium::draw_section_row)
VS2_GAME_FUNCTION(0x0C0FBBAE, stadium_draw_kind_sections, game::stadium::draw_kind_sections)
