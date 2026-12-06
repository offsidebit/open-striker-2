// bracket_draw_marker_panel: one frame of the bracket screen's marker panel - three rows of team cells (each a
// name sprite, a flag sprite, two pairs of slot cells and a bar), sliding in from the right one after the other
// over the record's frame counter (+8; row 1 from frame 60, row 2 from 80, row 3 from 100 back, 8 units a frame),
// the rows of teams still in play (state byte not 112) blinking on the match clock, then the turning 3D marker
// model of the clock's phase (13..15) and the fades. At frame 110 it waits for button 4 (two sounds, frame 111);
// otherwise the counter runs on and the step reports 1 once it has passed 181.
//
// Register protocol (tools/reg_liveness.py over the callees): hud_draw_unit_sprite (asset, x, y, depth) and
// hud_draw_sprite_alpha (asset, x, y, scale x, scale y, depth, alpha) read only their arguments; the original keeps
// its depths and the blink constants in fr12..fr15 (saved and restored) and none of its callees reads them;
// hud_marker_first_pair reaches gbr and r14 (the context, unchanged here); model_draw_index_unit reads XMTRX, built
// here exactly as the original builds it (identity, translation, Y rotation by the record's angle +10).
// math_mod_int / math_div_int (r1/r0 protocol, scratch only) are computed natively (game_mod, game_div).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"
#include "math/fsca.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;       // hud_draw_unit_sprite(asset, x, y, depth)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kPlayPanelSound = 0x0C116052;       // snd_play_se_command_3(sound)
constexpr uint32_t kButton4Free = 0x0C1157E0;          // input_button_4_free(side)
constexpr uint32_t kPlaySound = 0x0C11603E;            // snd_play_se_command_2(sound)
constexpr uint32_t kSetOffset = 0x0C114C2C;            // gfx_set_offset_vec3(x, y, z)
constexpr uint32_t kSetFov = 0x0C11476A;               // camera_set_fov(fov)
constexpr uint32_t kMarkerFirstPair = 0x0C08C760;      // hud_marker_first_pair()
constexpr uint32_t kLookAtObjSave = 0x0C076E9C;        // gfx_camera_look_at_obj_save(camera)
constexpr uint32_t kDrawModel = 0x0C1145A6;            // model_draw_index_unit(model)

// The context: the control record (+12, its side byte at +10), the camera (+28), the match clock (+52: the
// frame counter word at +44, the phase halfword at +10).
constexpr uint32_t kCtxControl = 12, kControlSide = 10;
constexpr uint32_t kCtxCamera = 28, kCtxClock = 52, kClockCounter = 44, kClockPhase = 10;
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kSessionMode = 2;            // signed byte
constexpr int32_t kSharedMode = 1, kSharedSide = 2;

// The record (r4).
constexpr uint32_t kFlag = 7, kFrame = 8, kAngle = 10;           // s8, s16, s16
constexpr uint32_t kPairA = 68, kPairATeam = 69, kPairB = 70;     // two (state, team) byte pairs
constexpr uint32_t kRow1State = 72, kRow1Team = 73, kRow3State = 78, kRow3Team = 79;  // s8
constexpr int32_t kOutState = 112;   // a row in this state does not blink

// Per team: name sprite (s16), four flag sprites (s16; the first row animates entries 1..3), highlight sprite.
constexpr uint32_t kTeamNames = 0x0C12E454, kTeamFlags = 0x0C12E604, kTeamHighlights = 0x0C12E4A4;
constexpr uint32_t kRow2BarSprite = 0x0C12E4F4, kRow3BarSprite = 0x0C12E4F6;   // s16 each

constexpr int32_t kRowCells = 2;   // r10

// Depths.
constexpr float kTopDepth = 0x1.04d55p-9f;        // 0.00199 (0x3B026AA8)
constexpr float kRowDepth = 0x1.0385c4p-9f;       // 0.00198 (0x3B01C2E2)
constexpr float kBlinkDepth = 0x1.02ddfcp-9f;     // 0.001975 (0x3B016EFE)
constexpr float kCellDepth = 0x1.023638p-9f;      // 0.00197 (0x3B011B1C)
constexpr float kHighlightDepth = 0x1.018e72p-9f; // 0.001965 (0x3B00C739)
constexpr float kBarDepth = 0x1.042d88p-9f;       // 0.001985 (0x3B0216C4)
constexpr float kFadeDepth = 0x1.003ee8p-9f;      // 0.001955 (0x3B001F74)

// The blink: |((clock + phase) mod 60) - 30| / 50 + 0.4.
constexpr int32_t kBlinkPeriod = 60, kBlinkHalf = 30;
constexpr float kBlinkDivisor = 50.0f;
constexpr float kBlinkBase = 0x1.999998p-2f;      // 0.4 (0x3ECCCCCC)

constexpr float kSlideStep = 8.0f;

// The 3D marker: translation and models per clock phase.
constexpr float kMarkerY = -0x1.b851eap-2f;       // -0.43 (0xBEDC28F5)
constexpr float kMarkerZ = 0x1.3d70a2p+1f;        // 2.48 (0x401EB851)
constexpr float kMarkerX14 = 0x1.d70a3cp-2f;      // 0.46 (0x3EEB851E)
constexpr float kMarkerX13 = 0x1.eb851ep-2f;      // 0.48 (0x3EF5C28F)
constexpr float kMarkerX15 = 0x1.051eb8p-1f;      // 0.51 (0x3F028F5C)

int32_t s8(uint32_t address) { return load<int8_t>(address); }
int32_t s16(uint32_t address) { return load<int16_t>(address); }
// A sprite id read with mov.w (sign-extended).
uint32_t sprite_at(uint32_t address) { return static_cast<uint32_t>(s16(address)); }
// Byte index * stride, as the original's shifts of the sign-extended byte.
uint32_t scaled(int32_t index, uint32_t stride) { return static_cast<uint32_t>(index) * stride; }

void unit_sprite(uint32_t asset, float x, float y, float depth) { call_game(kDrawUnitSprite, asset, x, y, depth); }
void alpha_sprite(uint32_t asset, float x, float y, float scaleX, float scaleY, float depth, float alpha) {
    call_game(kDrawSpriteAlpha, asset, x, y, scaleX, scaleY, depth, alpha);
}

float blink(ContextPointer context, uint32_t phase) {
    const uint32_t clock = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + kClockCounter) + phase;
    const uint32_t centred = static_cast<uint32_t>(game_mod(static_cast<int32_t>(clock), kBlinkPeriod)) - kBlinkHalf;
    return std::fabs(static_cast<float>(static_cast<int32_t>(centred))) / kBlinkDivisor + kBlinkBase;
}

// (from - frame) * 8, never below 0 (the original stores the product, then 0 if 0 > it).
float slide(uint32_t record, int32_t from) {
    float x = static_cast<float>(from - s16(record + kFrame)) * kSlideStep;
    if (0.0f > x) x = 0.0f;
    return x;
}

// i mod 2 with the sign of i (the original's cmp/pz, and #1 / neg sequence).
float cell_parity(int32_t i) { return static_cast<float>(i % 2); }

// The second x of a cell pair: (72 p + 216 p) + slide + 160 (fmul, then fmac, then two fadd).
float far_cell_x(float p, float slideX) { return (72.0f * p + p * 216.0f) + slideX + 160.0f; }

// Rows 2 and 3: the two cell pairs with their bars (loops at 0C0885AC / 0C0889E0).
void draw_cells(float slideX, float y, float barY, uint32_t barSprite, uint32_t loopHead) {
    constexpr uint32_t kCellLeft = 19586, kCellMiddle = 19585, kCellRight = 19587;
    int32_t i = 0;
    for (;;) {
        const float p = cell_parity(i);
        const float x = p * 80.0f + slideX;   // fmac
        unit_sprite(kCellLeft, x + 88.0f, y, kRowDepth);
        const float width = p * 26.0f;
        alpha_sprite(kCellMiddle, x + 96.0f, y, width + 8.0f, 1.0f, kRowDepth, 1.0f);
        unit_sprite(kCellRight, far_cell_x(p, slideX), y, kRowDepth);
        alpha_sprite(sprite_at(barSprite), x + 92.0f, barY, width + 9.0f, 5.0f, kBarDepth, 1.0f);
        ++i;
        if (i >= kRowCells) break;
        loop_back_edge(loopHead);
    }
}

// The same cells blinking over them (loops at 0C088734 / 0C088B5C).
void blink_cells(ContextPointer context, uint32_t phase, float slideX, float y, uint32_t loopHead) {
    constexpr uint32_t kBlinkLeft = 19575, kBlinkMiddle = 19574, kBlinkRight = 19576;
    int32_t i = 0;
    for (;;) {
        const float p = cell_parity(i);
        const float x = p * 80.0f + slideX;   // fmac
        alpha_sprite(kBlinkLeft, x + 88.0f, y, 1.0f, 1.0f, kBlinkDepth, blink(context, phase));
        alpha_sprite(kBlinkMiddle, x + 96.0f, y, p * 26.0f + 8.0f, 1.0f, kBlinkDepth, blink(context, phase));
        alpha_sprite(kBlinkRight, far_cell_x(p, slideX), y, 1.0f, 1.0f, kBlinkDepth, blink(context, phase));
        ++i;
        if (i >= kRowCells) break;
        loop_back_edge(loopHead);
    }
}

}  // namespace

// bracket_draw_marker_panel @0C08818C(record), context in r14: see above. Returns 1 once the frame counter has
// passed 181, else 0.
int32_t bracket_draw_marker_panel_step(uint32_t record, ContextPointer context) {
    constexpr uint32_t kNoPhase = 0, kHalfPhase = 30;
    math::require_single_moves("bracket_draw_marker_panel entered with FPSCR.SZ=1");
    const SavedCalleeSavedFloats savedFloats;   // the original saves and restores fr12..fr15
    const GuestFrame frame(148);                // r8..r13, fr12..fr15, pr and 104 bytes of locals
    const uint32_t ctx = context.address;

    int32_t side = s8(load<uint32_t>(ctx + kCtxControl) + kControlSide);
    if (s8(load<uint32_t>(kSessionRecordPointer) + kSessionMode) > kSharedMode) side = kSharedSide;
    call_game(kSideControllerClass, static_cast<uint32_t>(side));

    // The frame of the panel.
    unit_sprite(19589, 0.0f, 104.0f, kTopDepth);
    unit_sprite(19590, 512.0f, 104.0f, kTopDepth);
    unit_sprite(19564, 80.0f, 136.0f, kRowDepth);
    alpha_sprite(19569, 80.0f, 136.0f, 1.0f, 1.0f, kBlinkDepth, blink(context, kHalfPhase));
    if (s8(record + kFlag) == 1)
        alpha_sprite(17863, -8.0f, -8.0f, 82.0f, 62.0f, 10.0f, 0x1.63bcd2p-3f /* 0.1737 (0x3E31DE69) */);
    if (s16(record + kFrame) == 100) call_game(kPlayPanelSound, 153u);

    // Row 1: the record's team (+73) with its animated flag.
    const float slide1 = slide(record, 60);
    const int32_t team1 = s8(record + kRow1Team);
    const float name1X = slide1 + 248.0f;
    unit_sprite(sprite_at(kTeamNames + scaled(team1, 2)), name1X, 216.0f, kCellDepth);
    alpha_sprite(19578, name1X, 243.0f, 26.0f, 1.0f, kCellDepth, 1.0f);
    {
        const int32_t clock = load<int32_t>(load<uint32_t>(ctx + kCtxClock) + kClockCounter);
        const uint32_t flag = scaled(game_mod(game_div(clock, 7), 3) + 1, 2);
        alpha_sprite(sprite_at(kTeamFlags + scaled(s8(record + kRow1Team), 8) + flag), slide1 + 132.0f, 200.0f, 1.5f,
                     1.5f, kCellDepth, 1.0f);
    }
    const float cell1X = slide1 + 48.0f, middle1X = slide1 + 104.0f, end1X = slide1 + 480.0f;
    unit_sprite(19581, cell1X, 176.0f, kRowDepth);
    alpha_sprite(19580, middle1X, 176.0f, 47.0f, 1.0f, kRowDepth, 1.0f);
    unit_sprite(19582, end1X, 176.0f, kRowDepth);
    if (s8(record + kRow1State) != kOutState) {
        alpha_sprite(19577, name1X, 240.0f, 26.0f, 1.0f, kHighlightDepth, blink(context, kNoPhase));
        alpha_sprite(sprite_at(kTeamHighlights + scaled(s8(record + kRow1Team), 2)), name1X, 216.0f, 1.0f, 1.0f,
                     kHighlightDepth, blink(context, kNoPhase));
        alpha_sprite(19562, cell1X, 176.0f, 1.0f, 1.0f, kBlinkDepth, blink(context, kNoPhase));
        alpha_sprite(19561, middle1X, 176.0f, 47.0f, 1.0f, kBlinkDepth, blink(context, kNoPhase));
        alpha_sprite(19563, end1X, 176.0f, 1.0f, 1.0f, kBlinkDepth, blink(context, kNoPhase));
    }

    // Row 2: the other team of the pair (+68 or, when +69 is the record's team, +70).
    const float slide2 = slide(record, 80);
    const uint32_t pair = s8(record + kRow1Team) == s8(record + kPairATeam) ? record + kPairB : record + kPairA;
    const int32_t team2 = s8(pair + 1);
    const int32_t state2 = s8(pair);
    const float name2X = slide2 + 232.0f;
    unit_sprite(sprite_at(kTeamNames + scaled(team2, 2)), name2X, 320.0f, kCellDepth);
    unit_sprite(sprite_at(kTeamFlags + scaled(team2, 8)), slide2 + 176.0f, 320.0f, kCellDepth);
    draw_cells(slide2, 312.0f, 316.0f, kRow2BarSprite, 0x0C0885AC);
    alpha_sprite(19578, name2X, 344.0f, 26.0f, 1.0f, kCellDepth, 1.0f);
    const float middle2X = slide2 + 96.0f, end2X = slide2 + 112.0f;
    unit_sprite(19565, middle2X, 320.0f, kCellDepth);
    unit_sprite(19567, end2X, 320.0f, kCellDepth);
    if (state2 != kOutState) {
        alpha_sprite(sprite_at(kTeamHighlights + scaled(team2, 2)), name2X, 320.0f, 1.0f, 1.0f, kHighlightDepth,
                     blink(context, kHalfPhase));
        blink_cells(context, kHalfPhase, slide2, 312.0f, 0x0C088734);
        alpha_sprite(19577, name2X, 341.0f, 26.0f, 1.0f, kHighlightDepth, blink(context, kHalfPhase));
        alpha_sprite(19570, middle2X, 320.0f, 1.0f, 1.0f, kHighlightDepth, blink(context, kHalfPhase));
        alpha_sprite(19572, end2X, 320.0f, 1.0f, 1.0f, kHighlightDepth, blink(context, kHalfPhase));
    }

    // Row 3: the team at +79.
    const float slide3 = slide(record, 100);
    const float name3X = slide3 + 232.0f;
    unit_sprite(sprite_at(kTeamNames + scaled(s8(record + kRow3Team), 2)), name3X, 368.0f, kCellDepth);
    unit_sprite(sprite_at(kTeamFlags + scaled(s8(record + kRow3Team), 8)), slide3 + 176.0f, 368.0f, kCellDepth);
    draw_cells(slide3, 360.0f, 364.0f, kRow3BarSprite, 0x0C0889E0);
    alpha_sprite(19578, name3X, 392.0f, 26.0f, 1.0f, kCellDepth, 1.0f);
    const float middle3X = slide3 + 96.0f, end3X = slide3 + 112.0f;
    unit_sprite(19566, middle3X, 368.0f, kCellDepth);
    unit_sprite(19568, end3X, 368.0f, kCellDepth);
    if (s8(record + kRow3State) != kOutState) {
        alpha_sprite(sprite_at(kTeamHighlights + scaled(s8(record + kRow3Team), 2)), name3X, 368.0f, 1.0f, 1.0f,
                     kHighlightDepth, blink(context, kNoPhase));
        blink_cells(context, kNoPhase, slide3, 360.0f, 0x0C088B5C);
        alpha_sprite(19577, name3X, 389.0f, 26.0f, 1.0f, kHighlightDepth, blink(context, kNoPhase));
        alpha_sprite(19571, middle3X, 368.0f, 1.0f, 1.0f, kHighlightDepth, blink(context, kNoPhase));
        alpha_sprite(19573, end3X, 368.0f, 1.0f, 1.0f, kHighlightDepth, blink(context, kNoPhase));
    }

    // The 3D marker: camera at (0, 0, 5) looking at the origin, the model turning by 24 a frame.
    call_game(kSetOffset, 1.0f, -1.0f, 1.0f);
    call_game(kSetFov, 6144u);
    call_game(kMarkerFirstPair);
    store<float>(load<uint32_t>(ctx + kCtxCamera) + 0, 0.0f);   // the pointer is re-read for every store
    store<float>(load<uint32_t>(ctx + kCtxCamera) + 4, 0.0f);
    store<float>(load<uint32_t>(ctx + kCtxCamera) + 8, 5.0f);
    store<float>(load<uint32_t>(ctx + kCtxCamera) + 24, 0.0f);
    store<float>(load<uint32_t>(ctx + kCtxCamera) + 28, 0.0f);
    store<float>(load<uint32_t>(ctx + kCtxCamera) + 32, 0.0f);
    call_game(kLookAtObjSave, load<uint32_t>(ctx + kCtxCamera));
    store<int16_t>(record + kAngle, static_cast<int16_t>(s16(record + kAngle) + 24));

    gfx::vector_unit::load_identity();
    float markerX = 0.0f;
    uint32_t model = 0;
    switch (s16(load<uint32_t>(ctx + kCtxClock) + kClockPhase)) {
        case 14: markerX = kMarkerX14, model = 28695; break;
        case 13: markerX = kMarkerX13, model = 28696; break;
        case 15: markerX = kMarkerX15, model = 28697; break;
        default: break;
    }
    if (model != 0) {
        gfx::vector_unit::translate(markerX, kMarkerY, kMarkerZ);
        const math::SineCosine turn = math::fsca_sin_cos(static_cast<uint16_t>(s16(record + kAngle)));
        gfx::vector_unit::rotate_y(turn.sin, turn.cos);
        call_game(kDrawModel, model);
    }

    // Frame 110 waits for button 4; otherwise the backdrop fades and the counter runs on.
    constexpr int16_t kWaitFrame = 110, kLastFrame = 181;
    if (s16(record + kFrame) == kWaitFrame) {
        if (call_game<uint32_t>(kButton4Free, static_cast<uint32_t>(side)) == 0) {
            g_cpu.t = 1;   // tst r0,r0
            return 0;
        }
        call_game(kPlaySound, 286u);
        call_game(kPlaySound, 285u);
        store<int16_t>(record + kFrame, static_cast<int16_t>(kWaitFrame + 1));
        return 0;
    }
    constexpr uint32_t kBackdropSprite = 17856;
    if (s16(record + kFrame) < 20) {
        const float alpha = std::fabs(static_cast<float>(20 - s16(record + kFrame)) / 20.0f);
        alpha_sprite(kBackdropSprite, -8.0f, -8.0f, 82.0f, 62.0f, kFadeDepth, alpha);
    }
    if (s16(record + kFrame) > kWaitFrame) {
        const float alpha = std::fabs(static_cast<float>(kWaitFrame - s16(record + kFrame)) / 70.0f);
        alpha_sprite(kBackdropSprite, -8.0f, -8.0f, 82.0f, 62.0f, kFadeDepth, alpha);
    }
    store<int16_t>(record + kFrame, static_cast<int16_t>(s16(record + kFrame) + 1));
    const bool done = s16(record + kFrame) > kLastFrame;
    g_cpu.t = done ? 1 : 0;   // cmp/gt
    return done ? 1 : 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08818C, bracket_draw_marker_panel, game::competition::bracket_draw_marker_panel_step)
