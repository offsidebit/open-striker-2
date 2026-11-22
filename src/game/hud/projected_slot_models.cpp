// hud_draw_projected_slot_models: in the match mode 3 overlay (phase 2), the two models of one side's slot - its
// leader's marker and a slot-state model under it - drawn just past the near plane. Where they go depends on the
// clock's step: at fixed overlay places in steps 0 and 10, next to HUD layout cells in steps 7..9, otherwise over
// the leader himself. A leader the camera does not see gets the models pinned to the screen edge, pointing toward
// him, with the slot model blinking at a rate set by his distance from the camera.
//
// Register state: the original keeps 320, a pixel-to-near-plane factor, -1 and 0 in the callee-saved fr12..fr15
// (saved and restored). No callee reads them: camera_project_point reads its arguments (r4..r6, fr4..fr8) and
// XMTRX, and its fr12 read is math_mtx_postmultiply saving and restoring the caller's fr12; the model drawers,
// read with bank swaps taken into account, need only their model id and XMTRX; gfx_set_ctx_1 reads fr4,
// match_get_slot_state r4 and r14, math_atan2_fixed fr4/fr5, player_get_pos_out r4..r7. So nothing is handed over
// through registers besides the arguments, and XMTRX is built here exactly as the original builds it.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "hud/matrix_steps.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSetDrawScale = 0x0C02B420;    // gfx_set_ctx_1(value)
constexpr uint32_t kDrawModelFast = 0x0C1146EE;   // model_draw_index_fast(id)
constexpr uint32_t kSlotState = 0x0C0AC750;       // match_get_slot_state(slot)
constexpr uint32_t kScreenWord = 0x0C12251A;      // gd_status_second_word_get()
constexpr uint32_t kProjectPoint = 0x0C10CE0C;    // camera_project_point(view, &x, &y, x, y, z, w, focal) -> depth
constexpr uint32_t kPlayerGetPos = 0x0C07A406;    // player_get_pos_out(object, &x, &y, &z)

// Context words.
constexpr uint32_t kCtxOptions = 0x0C, kCtxExcluded = 0x18, kCtxCamera = 0x1C, kCtxClock = 0x34;
constexpr uint32_t kCtxTeams = 0x4C, kCtxSideRecords = 0x54, kCtxPlayers = 0xC4;
constexpr uint32_t kExcludedSlot = 8;                 // u8 of the record at context +0x18
constexpr uint32_t kSideRecordReady = 28;             // s32 of the side record at context +0x54
// The clock record.
constexpr uint32_t kClockReplay = 2, kClockMatchMode = 4, kClockPhase = 10, kClockStep = 16;   // s16
constexpr uint32_t kClockSubStep = 20;                // s16
constexpr uint32_t kClockCountdown = 32;              // s32
constexpr uint32_t kClockFlags = 44;                  // s32: blink and spin bits
constexpr uint32_t kClockSideSwap = 84;               // s32
// The options record.
constexpr uint32_t kOptionsFirstSide = 44, kOptionsSecondSide = 80;   // s8, -2 = not set
constexpr uint32_t kOptionsRows = 36, kOptionsRowSize = 36;           // one row per slot
constexpr uint32_t kRowShown = 24;                                    // s8
constexpr uint32_t kTeamLeader = 776;                                 // s32: index of the leading player
// The player record.
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kPlayerState = 3328;               // pointer to the state record
constexpr uint32_t kStateSlotFlag = 14;               // s8: 1 adds the small badge under the marker

constexpr uint32_t kBlockingFlag = 0x0C25B77C;        // s32: 1 hides the models in step 0 when no side swap
constexpr uint32_t kSlotHeadings = 0x0C2E46EC;        // s32 per slot: the edge heading toward the leader
constexpr uint32_t kPinnedToEdge = 0x0C2E46F4;        // u8 per slot: 1 while the leader is off screen
// HUD layout cells (inferred): u8 column at +4 and row at +5, in 8-pixel units.
constexpr uint32_t kStepZeroCell = 0x0C1A3D94;
constexpr uint32_t kFirstCellA = 0x0C1A426E, kFirstCellB = 0x0C1A424A;
constexpr uint32_t kSecondCellA = 0x0C1A425C, kSecondCellB = 0x0C1A428C;
constexpr uint32_t kCellColumn = 4, kCellRow = 5;

constexpr uint32_t kMarkerModels = 0x0C12E8A4;        // s16[9] per marker style, indexed by slot state
constexpr uint32_t kMarkerRowSize = 18;
constexpr uint32_t kSlotModels = 0x0C12E880;          // s16 per slot state
constexpr uint32_t kFarSlotModels = 0x0C12E892;       // s16 per slot state, for a leader off screen
constexpr int32_t kNoModel = -1;
constexpr uint32_t kBadgeModel = 29048;

constexpr int32_t kQuarterTurn = 16384, kHalfTurn = 32768, kThreeQuarterTurn = 49152;
constexpr int32_t kMinimumGap = 1536;                 // binary angle between the two sides' edge headings

constexpr float kHalfWidth = 320.0f, kHalfHeight = 240.0f, kCell = 8.0f;
constexpr float kPixelToNear = 0x1.f75104p-11f;       // 0.00096 (0x3A7BA882)
constexpr float kNearDepth = -1.0f;
constexpr float kLeaderHeight = 0x1.ccccccp-1f;       // 0.9 (0x3F666666)
constexpr float kMarkerHeight = 0x1.d99998p+0f;       // 1.85 (0x3FECCCCC): the point above the leader
constexpr float kHeadScale = -1.0f;                   // the projection scale passed for that point
constexpr float kEdgeX = 0x1.3a92a2p-2f;              // 0.3072 (0x3E9D4951)
constexpr float kEdgeY = 0x1.d7dbf2p-3f;              // 0.2304 (0x3E6BEDF9)
constexpr float kEdgeLimitX = 0x1.1d14e2p-2f;         // 0.2784 (0x3E8E8A71)
constexpr float kEdgeLimitY = 0x1.61e4f4p-3f;         // 0.1728 (0x3E30F27A)
constexpr float kEdgeInset = 0x1.d7dbf2p-6f;          // 0.0288 (0x3CEBEDF9)
constexpr float kBlinkStart = -3.0f, kBlinkSpan = 5.0f;
constexpr int32_t kSlowestBlink = 5;
constexpr float kMarkerScale = 0x1.999998p-4f;        // 0.1 (0x3DCCCCCC)
constexpr float kBadgeOffset = 0.25f;
constexpr float kBadgeScale = 0x1.999998p-1f;         // 0.8 (0x3F4CCCCC)
constexpr float kBadgeDrawScale = 0x1.47ae10p-4f;     // 0.08 (0x3DA3D708)

// The frame: r8..r13, fr12..fr15 and pr pushed, then 72 bytes of locals. The projections write the screen points
// to words 0..12, player_get_pos_out the camera's position to 24..32; the two models' places are 48..56 and
// 60..68 (x, y, near depth).
constexpr uint32_t kSavedBytes = 116;
constexpr uint32_t kScreenX = 0, kScreenY = 4, kEdgeScreenX = 8, kEdgeScreenY = 12;
constexpr uint32_t kCameraPos = 24, kMarkerPlace = 48, kSlotPlace = 60;

// Where the two models go: the marker's and the slot model's near-plane x/y, and the slot model's turns.
struct Placement {
    float markerX = 0.0f, markerY = 0.0f, slotX = 0.0f, slotY = 0.0f;
    int32_t slotModel = kNoModel;
    uint32_t roll = 0, yaw = 0;
};

uint32_t clock_of(uint32_t ctx) { return load<uint32_t>(ctx + kCtxClock); }

uint32_t slot_state(uint32_t slot) { return call_game<uint32_t>(kSlotState, slot); }

int32_t model_for_state(uint32_t table, uint32_t state) {
    return load<int16_t>(table + 2 * signed_index(static_cast<int8_t>(state)));
}

// The slot model's spin: the clock flags times 1024 modulo half a turn; the second half of that range is moved a
// half turn on, so the model never shows its back.
uint32_t spin_yaw(uint32_t ctx) {
    const uint32_t flags = load<uint32_t>(clock_of(ctx) + kClockFlags);
    uint32_t yaw = static_cast<uint32_t>(game_mod(static_cast<int32_t>(flags << 10), kHalfTurn)) & 0xFFFF;
    if (static_cast<int32_t>(yaw) > kQuarterTurn) yaw += kHalfTurn;
    return yaw;
}

// A pixel position on the 640x480 screen (origin top-left) as a near-plane offset from the centre.
float near_x(float pixels) { return (kHalfWidth - pixels) * kPixelToNear; }
float near_y(float pixels) { return (kHalfHeight - pixels) * kPixelToNear; }

// The fixed places of steps 0 and 10 and the layout-cell places of steps 7..9.
void place_step_zero(Placement& p, uint32_t ctx, uint32_t slot) {
    constexpr float kMarkerX = -0x1.b74bc4p-3f;        // -0.2145 (0xBE5BA5E2)
    constexpr float kSlotOffset = 0x1.a9fbe4p-5f;      // 0.052 (0x3D54FDF2)
    constexpr float kFirstRow = 20.0f, kSecondRow = 30.0f;
    p.markerX = kMarkerX;
    const float halfRow = static_cast<float>(load<uint8_t>(kStepZeroCell + kCellRow)) / 2.0f;
    const float row = halfRow + (slot == 0 ? kFirstRow : kSecondRow);
    p.markerY = near_y(row * kCell);
    p.slotModel = model_for_state(kSlotModels, slot_state(slot));
    p.slotX = p.markerX + kSlotOffset;
    p.slotY = p.markerY;
    p.roll = kQuarterTurn;
    p.yaw = spin_yaw(ctx);
}

void place_step_ten(Placement& p, uint32_t ctx, uint32_t slot) {
    constexpr float kMarkerX = -0x1.063f12p-2f;        // -0.2561 (0xBE831F89)
    constexpr float kFirstY = 0x1.c49ba2p-4f;          // 0.1105 (0x3DE24DD1)
    constexpr float kSecondY = -0x1.2a3052p-5f;        // -0.0364 (0xBD151829)
    constexpr float kSlotOffset = 0x1.6872b0p-5f;      // 0.044 (0x3D343958)
    p.markerX = kMarkerX;
    p.markerY = slot == 0 ? kFirstY : kSecondY;
    p.slotModel = model_for_state(kSlotModels, slot_state(slot));
    p.slotX = p.markerX + kSlotOffset;
    p.slotY = p.markerY;
    p.roll = kQuarterTurn;
    p.yaw = spin_yaw(ctx);
}

void place_at_cells(Placement& p, uint32_t ctx, uint32_t slot) {
    constexpr float kSlotOffset = 0x1.6872b0p-5f;      // 0.044 (0x3D343958)
    constexpr float kSlotOffsetLeft = -0x1.6872b0p-5f; // -0.044 (0xBD343958)
    constexpr int32_t kFirstColumns = 88, kSecondColumns = 2, kScreenRowBase = 33;
    int32_t columns;
    if (slot == 0) {
        const int32_t a = load<uint8_t>(kFirstCellA + kCellColumn), b = load<uint8_t>(kFirstCellB + kCellColumn);
        columns = -(2 * a) - b + kFirstColumns;
    } else {
        const int32_t a = load<uint8_t>(kSecondCellA + kCellColumn), b = load<uint8_t>(kSecondCellB + kCellColumn);
        columns = a - b - kSecondColumns;
    }
    p.markerX = near_x(static_cast<float>(columns * 8));
    const int32_t screenRow = call_game<int32_t>(kScreenWord) + kScreenRowBase;
    const float row = static_cast<float>(screenRow) + static_cast<float>(load<uint8_t>(kSecondCellB + kCellRow)) / 2.0f;
    p.markerY = near_y(row * kCell);
    p.slotModel = model_for_state(kSlotModels, slot_state(slot));
    p.slotY = p.markerY;
    if (slot == 0) {
        p.slotX = p.markerX + kSlotOffset;
        p.roll = kQuarterTurn;
    } else {
        p.slotX = p.markerX + kSlotOffsetLeft;
        p.roll = kThreeQuarterTurn;
    }
    p.yaw = spin_yaw(ctx);
}

float project(uint32_t view, const GuestFrame& frame, uint32_t x, uint32_t y, uint32_t player, float height, float w,
              float focal) {
    return call_game<float>(kProjectPoint, view, frame[x], frame[y], load<float>(player + kPlayerX), height,
                            load<float>(player + kPlayerZ), w, focal);
}

// The two sides' edge headings are kept at least kMinimumGap apart: the second side's is moved away from the
// first's, on the first's side of zero, wrapped to 16 bits as the original does.
int32_t separated_heading(int32_t heading) {
    const int32_t gap = static_cast<int16_t>(load<int32_t>(kSlotHeadings + 4) - load<int32_t>(kSlotHeadings));
    if ((static_cast<uint32_t>(gap < 0 ? -gap : gap) & 0xFFFF) >= static_cast<uint32_t>(kMinimumGap)) return heading;
    const int32_t first = load<int32_t>(kSlotHeadings);
    const int32_t away = (first >= 0 ? 1 : -1) * kMinimumGap;
    const int32_t moved = away + first;
    if (moved >= 0) return static_cast<int32_t>(static_cast<uint32_t>(moved) & 0xFFFF);
    return -static_cast<int32_t>(static_cast<uint32_t>(-away - first) & 0xFFFF);
}

// The leader is off screen: the models are pinned to an ellipse around the screen centre in the direction of his
// projection, the marker a little inside, and the slot model blinks (or hides) by his distance from the camera.
void place_pinned(Placement& p, uint32_t ctx, uint32_t slot, uint32_t player, uint32_t view, const GuestFrame& frame) {
    const ContextPointer context{ctx};
    store<uint8_t>(kPinnedToEdge + slot, 1);
    const float behind = -project(view, frame, kEdgeScreenX, kEdgeScreenY, player, kMarkerHeight, 0.0f, kHeadScale);
    const float screenX = load<float>(frame[kEdgeScreenX]), screenY = load<float>(frame[kEdgeScreenY]);
    int32_t heading = static_cast<int16_t>(context_angle(context, -screenX, screenY));
    if (0.0f > behind) heading = static_cast<int32_t>(static_cast<uint32_t>(heading + kHalfTurn) & 0xFFFF);
    // The original re-encodes the heading as sign and 16-bit magnitude before storing it, which gives it back.
    store<int32_t>(kSlotHeadings + 4 * slot, heading);
    if (slot == 1 && load<int8_t>(kPinnedToEdge) != 0) heading = separated_heading(heading);

    g_cpu.fpul = static_cast<uint32_t>(heading);
    const math::SineCosine edge = math::fsca_sin_cos(static_cast<uint32_t>(heading));
    float x = -(edge.sin * kEdgeX);
    float y = edge.cos * kEdgeY;
    if (-kEdgeLimitX > x)
        x = -kEdgeLimitX;
    else if (x > kEdgeLimitX)
        x = kEdgeLimitX;
    if (-kEdgeLimitY > y)
        y = -kEdgeLimitY;
    else if (y > kEdgeLimitY)
        y = kEdgeLimitY;

    // The slot model turns to point from its place toward the leader's projection.
    const float towardX = load<float>(frame[kEdgeScreenX]) - x, towardY = y - load<float>(frame[kEdgeScreenY]);
    int32_t roll = static_cast<int16_t>(context_angle(context, towardX, towardY));
    if (0.0f > behind) roll = static_cast<int32_t>(static_cast<uint32_t>(kHalfTurn + roll) & 0xFFFF);
    g_cpu.fpul = static_cast<uint32_t>(roll);
    const math::SineCosine inward = math::fsca_sin_cos(static_cast<uint32_t>(roll));
    p.markerX = x - inward.sin * kEdgeInset;
    p.markerY = kEdgeInset * inward.cos + y;

    call_game(kPlayerGetPos, load<uint32_t>(ctx + kCtxCamera), frame[kCameraPos], frame[kCameraPos + 4],
              frame[kCameraPos + 8]);
    g_cpu.fr.f[4] = load<float>(player + kPlayerX) - load<float>(frame[kCameraPos]);
    g_cpu.fr.f[5] = kLeaderHeight - load<float>(frame[kCameraPos + 4]);
    g_cpu.fr.f[6] = load<float>(player + kPlayerZ) - load<float>(frame[kCameraPos + 8]);
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    const float distance = std::sqrt(g_cpu.fr.f[7]);
    int32_t blink = static_cast<int32_t>(op_ftrc((distance + kBlinkStart) / kBlinkSpan));
    if (blink < 0) blink = 0;
    if (blink > kSlowestBlink) blink = kSlowestBlink;
    if ((load<int32_t>(clock_of(ctx) + kClockFlags) >> blink) & 1)
        p.slotModel = kNoModel;
    else
        p.slotModel = model_for_state(kFarSlotModels, slot_state(slot));
    p.slotX = x, p.slotY = y;
    p.roll = static_cast<uint32_t>(roll);
    p.yaw = 0;
}

// The leader is on screen: both models sit on his projection, the marker a little above.
void place_on_leader(Placement& p, uint32_t ctx, uint32_t slot, uint32_t player, uint32_t view,
                     const GuestFrame& frame) {
    constexpr float kMarkerLift = 0x1.6872b0p-5f;      // 0.044 (0x3D343958)
    store<uint8_t>(kPinnedToEdge + slot, 0);
    project(view, frame, kScreenX, kScreenY, player, kMarkerHeight, 0.0f, kHeadScale);
    p.yaw = spin_yaw(ctx);
    store<int32_t>(kSlotHeadings + 4 * slot, 0);
    p.markerX = load<float>(frame[kScreenX]);
    p.markerY = load<float>(frame[kScreenY]) + kMarkerLift;
    p.slotModel = model_for_state(kSlotModels, slot_state(slot));
    p.slotX = load<float>(frame[kScreenX]);
    p.slotY = load<float>(frame[kScreenY]);
    p.roll = 0;
}

}  // namespace

void draw_projected_slot_models(uint32_t slot, uint32_t view, float focal, ContextPointer context) {
    const uint32_t ctx = context.address;
    const auto options = [ctx] { return load<uint32_t>(ctx + kCtxOptions); };
    const auto step = [ctx] { return load<int16_t>(clock_of(ctx) + kClockStep); };

    if (load<int16_t>(clock_of(ctx) + kClockMatchMode) != 3) return;
    if (load<int16_t>(clock_of(ctx) + kClockPhase) != 2) return;
    if (load<int16_t>(clock_of(ctx) + kClockStep) > 9) return;
    if (load<int8_t>(options() + kOptionsFirstSide) == -2) return;
    if (load<int8_t>(options() + kOptionsSecondSide) == -2) return;
    if (step() == 0) {
        if (load<int32_t>(clock_of(ctx) + kClockSideSwap) == 1) return;
        if (step() == 0 && load<int32_t>(clock_of(ctx) + kClockSideSwap) == 0 && load<int32_t>(kBlockingFlag) == 1)
            return;
    }
    const uint32_t row = kOptionsRows + kOptionsRowSize * slot;
    if (step() >= 8) {
        if (step() == 9) {
            if (load<int16_t>(clock_of(ctx) + kClockSubStep) != 4) return;
            if (!(load<int32_t>(clock_of(ctx) + kClockCountdown) > 0)) return;
        }
        if (load<int8_t>(options() + row + kRowShown) == 0) return;
        if (load<uint8_t>(load<uint32_t>(ctx + kCtxExcluded) + kExcludedSlot) == slot) return;
    }

    math::require_single_moves("hud_draw_projected_slot_models entered with FPSCR.SZ=1");
    const uint32_t team = load<uint32_t>(ctx + kCtxTeams + 4 * slot);
    const uint32_t player = load<uint32_t>(ctx + kCtxPlayers + 4 * load<uint32_t>(team + kTeamLeader));
    const uint32_t style =
        load<int8_t>(options() + row + kRowShown) != 0 ? load<uint32_t>(clock_of(ctx) + kClockSideSwap) ^ slot : 2;
    const uint32_t markerRow = kMarkerModels + kMarkerRowSize * style;

    GuestFrame frame(kSavedBytes);
    int32_t markerModel;
    {
        PushedWords kept{markerRow};    // the original keeps the row address pushed across the call
        markerModel = model_for_state(markerRow, slot_state(slot));
    }

    Placement p;
    const int16_t placeStep = step();
    if (placeStep == 0) {
        place_step_zero(p, ctx, slot);
    } else if (placeStep == 10) {
        place_step_ten(p, ctx, slot);
    } else {
        bool placed = false;
        if (placeStep == 8 || placeStep == 9 || placeStep == 7) {
            const bool excluded = load<uint8_t>(load<uint32_t>(ctx + kCtxExcluded) + kExcludedSlot) == slot;
            const uint32_t sideRecord = ctx + kCtxSideRecords + 4 * slot;
            const bool waiting =
                !excluded && step() == 7 && load<int32_t>(load<uint32_t>(sideRecord) + kSideRecordReady) == 0;
            if (!excluded && !waiting) {
                place_at_cells(p, ctx, slot);
                placed = true;
            }
        }
        if (!placed) {
            if (load<int16_t>(clock_of(ctx) + kClockReplay) == 1) {
                markerModel = kNoModel;    // nothing is drawn during a replay
            } else {
                const float depth = project(view, frame, kScreenX, kScreenY, player, kLeaderHeight, 1.0f, focal);
                const bool offScreen = std::fabs(load<float>(frame[kScreenX])) > kHalfWidth ||
                                       std::fabs(load<float>(frame[kScreenY])) > kHalfHeight || 0.0f > -depth;
                if (offScreen)
                    place_pinned(p, ctx, slot, player, view, frame);
                else
                    place_on_leader(p, ctx, slot, player, view, frame);
            }
        }
    }

    if (markerModel != kNoModel) {
        store<float>(frame[kMarkerPlace], p.markerX);
        store<float>(frame[kMarkerPlace + 4], p.markerY);
        store<float>(frame[kMarkerPlace + 8], kNearDepth);
        matrix_steps::place_at(frame[kMarkerPlace]);
        matrix_steps::scale_columns(kMarkerScale, kMarkerScale, kMarkerScale);
        call_game(kSetDrawScale, kMarkerScale);
        call_game(kDrawModelFast, static_cast<uint32_t>(markerModel));
        const uint32_t state = load<uint32_t>(player + kPlayerState);
        if (load<int8_t>(state + kStateSlotFlag) == 1 && step() != 0 && step() != 9) {
            float badgeX;
            if (load<int8_t>(kPinnedToEdge + slot) == 1)
                badgeX = load<float>(frame[kMarkerPlace]) > 0.0f ? -kBadgeOffset : kBadgeOffset;
            else
                badgeX = slot != 0 ? kBadgeOffset : -kBadgeOffset;
            gfx::vector_unit::translate(badgeX, 0.0f, 0.0f);
            matrix_steps::scale_columns(kBadgeScale, kBadgeScale, kBadgeScale);
            call_game(kSetDrawScale, kBadgeDrawScale);
            call_game(kDrawModelFast, kBadgeModel);
        }
    }
    if (p.slotModel == kNoModel) return;
    store<float>(frame[kSlotPlace], p.slotX);
    store<float>(frame[kSlotPlace + 4], p.slotY);
    store<float>(frame[kSlotPlace + 8], kNearDepth);
    matrix_steps::place_at(frame[kSlotPlace]);
    math::rotate_current_z(p.roll & 0xFFFF);
    math::rotate_current_y(p.yaw & 0xFFFF);
    call_game(kDrawModelFast, static_cast<uint32_t>(p.slotModel));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08D5E4, hud_draw_projected_slot_models, game::hud::draw_projected_slot_models)
