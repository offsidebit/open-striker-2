// Marker models drawn on players of the two team slots (team records at context +76): one player per team is
// chosen, the current matrix is set to that player's model matrix scaled by its size, and the markers are drawn
// with model_draw_index_unit.
//
// Register state: the original keeps 1.1 / 1.0 / a size in the callee-saved fr13..fr15 (saved and restored), and
// its callees read none of them - model_draw_index_unit's apparent float inputs are XMTRX, read after a bank swap
// (gfx_mtx_push), and gfx_set_ctx_1 reads only fr4. So the drawers get their inputs through XMTRX, which is built
// here as the original builds it. The original also saves MACL around its work; SavedMacl keeps that.
#include "abi.h"
#include "guest.h"
#include "hud/matrix_steps.h"
#include "math/current_matrix.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawModel = 0x0C1145A6;     // model_draw_index_unit(id)
constexpr uint32_t kSetDrawScale = 0x0C02B420;  // gfx_set_ctx_1(value)

// Context words.
constexpr uint32_t kCtxOptions = 0x0C, kCtxTeams = 0x4C, kCtxPlayers = 0xC4;
constexpr uint32_t kOptionsExcludedSlot = 35;               // s8: team slot drawn without markers
constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36;
constexpr uint32_t kSideVariant = 7;                        // s8 in an option side

// Team record.
constexpr uint32_t kTeamId = 0;              // s8
constexpr uint32_t kTeamFormation = 2;       // s8
constexpr uint32_t kTeamPlayers = 4;         // u32 per position: index into the context's player table
constexpr uint32_t kTeamSpecialPlayer = 44;  // u32: the player used for formation 37 when the team flag is 1
constexpr int8_t kFormationSpecial = 37;

// Player record.
constexpr uint32_t kPlayerActive = 0;        // u32, 0 = not in play
constexpr uint32_t kPlayerMode = 16;         // s8
constexpr uint32_t kPlayerTeamFlagIndex = 14;  // s8: index into kTeamFlags
constexpr uint32_t kPlayerMarkerIndex = 17;  // s8
constexpr uint32_t kPlayerSizeSteps = 19;    // s8: at least 1 enlarges the markers by kGrowth
constexpr uint32_t kPlayerFlags = 28;        // u32
constexpr uint32_t kPlayerScale = 1308;      // three floats
constexpr uint32_t kPlayerDrawScale = 1532;  // float
constexpr uint32_t kPlayerMatrix = 1920 + 320;  // 16 floats
constexpr uint32_t kPlayerState = 3328;      // pointer to the state record
constexpr uint32_t kStateUnavailable = 15;   // s8 in the state record
constexpr uint32_t kFlagDrawn = 0x2000;

constexpr uint32_t kTeamFlags = 0x0C2C023C;        // s32 per team id
constexpr uint32_t kFormationTable = 0x0C12E7FC;   // 3 bytes per formation: position index, variant column
constexpr uint32_t kFallbackPositions = 0x0C16E4C4;  // 11 bytes per formation
constexpr uint32_t kMarkerTables = 0x0C12E7E8;     // pointer per variant to a u16 model table
constexpr uint32_t kFallbackCandidates = 3;
constexpr float kGrowth = 0x1.199998p+0f;          // 1.1 (0x3F8CCCCC)

constexpr uint32_t kSavedBytes = 64;   // r8..r13, fr13..fr15, pr, macl and 20 bytes of locals

uint32_t player_record(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * index);
}

bool state_flag_is(uint32_t player, int8_t value) {
    return load<int8_t>(load<uint32_t>(player + kPlayerState) + kStateUnavailable) == value;
}

// The player table index of the team's marked player: the formation's leading position (or, in formation 37 with
// the team flag set, the team's special player); when that player is unavailable, the first available one of three
// fallback positions, else the team's first position.
uint32_t marked_player(ContextPointer context, uint32_t team, int8_t formation) {
    uint32_t index;
    if (formation == kFormationSpecial && load<int32_t>(kTeamFlags + 4 * load<int8_t>(team + kTeamId)) == 1) {
        index = load<uint32_t>(team + kTeamSpecialPlayer);
    } else {
        const uint32_t position = load<uint8_t>(kFormationTable + 3 * formation);
        index = load<uint32_t>(team + kTeamPlayers + 4 * position);
    }
    if (!state_flag_is(player_record(context, index), 1)) return index;

    // The candidates: positions 4, 9, 5 in formation 37, else entries 4, 2, 0 of the formation's fallback row. The
    // middle 2 is not a constant of the original: it stores the register holding its slot-loop limit (2) there.
    const int8_t candidates[kFallbackCandidates] = {4, static_cast<int8_t>(formation == kFormationSpecial ? 9 : 2),
                                                    static_cast<int8_t>(formation == kFormationSpecial ? 5 : 0)};
    index = load<uint32_t>(team + kTeamPlayers);
    const uint32_t fallbackRow = kFallbackPositions + static_cast<uint32_t>(multiply_s16(11, formation));
    for (const int8_t candidate : candidates) {
        const int32_t position = formation == kFormationSpecial
                                     ? candidate
                                     : load<uint8_t>(fallbackRow + static_cast<int32_t>(candidate));
        const uint32_t player = load<uint32_t>(team + kTeamPlayers + 4 * position);
        if (state_flag_is(player_record(context, player), 0)) return player;
    }
    return index;
}

}  // namespace

// hud_draw_slot_models_scaled: for both team slots except the one the options exclude, the marked player (when in
// play and flagged as drawn) gets its model matrix scaled by its size vector (times 1.1 when its size steps are at
// least 1), the draw scale set when the resulting size exceeds 1, and its markers: in mode 11 model 28882 or 28883
// (by the side's variant byte), in mode 9 model 28883; otherwise model 28886 first in mode 37 when the team flag is 1,
// then the variant's marker model.
void draw_slot_models_scaled(ContextPointer context) {
    constexpr uint32_t kSlots = 2;
    constexpr int8_t kModeVariant = 11, kModeFixed = 9, kModeSpecial = 37;
    constexpr uint32_t kModelPlain = 28882, kModelVariant = 28883, kModelSpecial = 28886;
    math::require_single_moves("hud_draw_slot_models_scaled entered with FPSCR.SZ=1");
    SavedMacl savedMacl;
    GuestFrame frame(kSavedBytes);

    const int8_t excluded = load<int8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsExcludedSlot);
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        if ((slot & 0xFF) == static_cast<uint8_t>(excluded)) continue;
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * slot);
        const int8_t formation = load<int8_t>(team + kTeamFormation);
        const uint32_t player = player_record(context, marked_player(context, team, formation));
        if ((load<uint32_t>(player + kPlayerFlags) & kFlagDrawn) == 0) continue;
        if (load<uint32_t>(player + kPlayerActive) == 0) continue;

        gfx::vector_unit::load_matrix(player + kPlayerMatrix);
        float sx = load<float>(player + kPlayerScale);
        const float drawScale = load<float>(player + kPlayerDrawScale);
        float sy = load<float>(player + kPlayerScale + 4);
        float sz = load<float>(player + kPlayerScale + 8);
        if (load<int8_t>(player + kPlayerSizeSteps) >= 1) {
            sz = sz * kGrowth, sy = sy * kGrowth, sx = sx * kGrowth;
            matrix_steps::scale_columns(sx, sy, sz);
            // The grown size is tested, but the unscaled one is what gets set.
            if (kGrowth * drawScale > 1.0f) call_game(kSetDrawScale, drawScale);
        } else {
            matrix_steps::scale_columns(sx, sy, sz);
            if (drawScale > 1.0f) call_game(kSetDrawScale, drawScale);
        }

        const uint32_t side = load<uint32_t>(context.address + kCtxOptions) + kOptionSides + kOptionSideSize * slot;
        const int8_t mode = load<int8_t>(player + kPlayerMode);
        if (mode == kModeVariant) {
            const uint32_t model = load<int8_t>(side + kSideVariant) == 0 ? kModelPlain : kModelVariant;
            call_game(kDrawModel, model);
            continue;
        }
        if (mode == kModeFixed) {
            call_game(kDrawModel, kModelVariant);
            continue;
        }
        if (mode == kModeSpecial &&
            load<int32_t>(kTeamFlags + 4 * load<int8_t>(player + kPlayerTeamFlagIndex)) == 1)
            call_game(kDrawModel, kModelSpecial);

        const uint32_t sideNow = load<uint32_t>(context.address + kCtxOptions) + kOptionSides + kOptionSideSize * slot;
        const uint32_t formationRow = kFormationTable + 3 * formation;
        const uint32_t variant = load<uint8_t>(formationRow + load<int8_t>(sideNow + kSideVariant) + 1);
        const uint32_t models = load<uint32_t>(kMarkerTables + 4 * variant);
        const int32_t marker = load<int8_t>(player + kPlayerMarkerIndex);
        call_game(kDrawModel, static_cast<uint32_t>(load<uint16_t>(models + 2 * marker)));
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08CF2A, hud_draw_slot_models_scaled, game::hud::draw_slot_models_scaled)
