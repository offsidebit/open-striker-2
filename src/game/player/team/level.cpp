// A team's 0..10 level byte (+688), recomputed every frame from the positions of a reference point and the two
// teams' distance bands. What the level stands for is not
// established; the code only shows how it is built.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDistanceBand = 0x0C1003FC;  // player_distance_band(record, distance) -> 0..3
constexpr uint32_t kOwnerCheck = 0x0C0E33BE;    // ai_point_is_free_lane(player, 3) -> non-zero / zero

// Team record fields.
constexpr uint32_t kOtherSide = 1;           // s8: index into MatchContext::team of the opposing team
constexpr uint32_t kScale = 52;              // float
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;  // s8 modes, picked by which of the two x values is larger
constexpr uint32_t kGoalLine = 72;           // float
constexpr uint32_t kRotation = 180;          // s8: 0, 1, 2
constexpr uint32_t kAttacking = 192;         // s8: 0, 1, ...
constexpr uint32_t kLevel = 688, kLevelPrevious = 689;  // s8
constexpr uint32_t kSlotFlags = 720;         // 4 bytes per side; byte +3 is tested
constexpr uint32_t kOwnX = 880;              // float
constexpr uint32_t kOtherX = 836;            // float of the opposing team

constexpr uint32_t kBandAdjust = 0x0C17AE30;  // float[4][4]: adjustment by (own band, opposing band)

// Context and world fields.
constexpr uint32_t kCtxState = 8, kCtxClockRecord = 24;
constexpr uint32_t kStateCode = 0;                         // word: 2 = a special state
constexpr uint32_t kStateFlag = 152, kStateKind = 156;     // word, u8: (1, 6) = another special state
constexpr uint32_t kStateHolder = 80;                      // word: a player index
constexpr uint32_t kClockX = 28;                           // float of the context's +24 record
constexpr uint32_t kWorldReference = 14488, kReferenceX = 8;  // pointer, float
constexpr uint32_t kWorldX = 14692;                        // float

int8_t mode_for(uint32_t team, float referenceX, float worldX) {
    return load<int8_t>(team + (referenceX > worldX ? kModeAhead : kModeBehind));
}

}  // namespace

// Saves the previous level (+689), picks an x value (the context clock record's +28 in state 2, 0 in the special
// state (1, 6), otherwise the reference point's x or the world's x by the mode bytes), derives an adjustment (0 in
// state 2; otherwise 10 when the team's slot flag is clear or its owner check gives 0, else the band table entry
// for both teams' distance bands, plus a rotation-dependent step) and stores
// ((x + 52.5 * goal line) * scale + adjustment) / 10, truncated and limited to 0..10, as the new level.
void team_update_level(uint32_t team, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 20;  // r8, r13, fr14, fr15 and pr
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);

    store<int8_t>(team + kLevelPrevious, load<int8_t>(team + kLevel));
    const uint32_t world = ctx.world();
    const float referenceX = load<float>(load<uint32_t>(world + kWorldReference) + kReferenceX);
    const float worldX = load<float>(world + kWorldX);

    float x;
    if (load<uint32_t>(ctx.state() + kStateCode) == 2) {
        x = load<float>(load<uint32_t>(context.address + kCtxClockRecord) + kClockX);
    } else {
        const uint32_t state = ctx.state();
        if (load<uint32_t>(state + kStateFlag) == 1 && load<uint8_t>(state + kStateKind) == 6) {
            x = 0.0f;
        } else {
            const int8_t wanted = load<int8_t>(team + kAttacking) == 0 ? 2 : 3;
            x = mode_for(team, referenceX, worldX) == wanted ? referenceX : worldX;
        }
    }

    float adjust;
    if (load<uint32_t>(ctx.state() + kStateCode) == 2) {
        adjust = 0.0f;
    } else {
        constexpr float kFixedAdjust = 10.0f;
        const int32_t otherSide = load<int8_t>(team + kOtherSide);
        bool fixed = load<int8_t>(team + kSlotFlags + 4 * static_cast<uint32_t>(otherSide) + 3) == 0;
        if (!fixed && load<int8_t>(team + kAttacking) == 1) {
            const float own = 10.0f * load<float>(team + kGoalLine) + load<float>(team + kOwnX);
            const uint32_t other = ctx.team(load<int8_t>(team + kOtherSide));
            const int8_t mode = load<int8_t>(team + (load<float>(other + kOtherX) > own ? kModeAhead : kModeBehind));
            if (mode == 2) {
                const uint32_t holderIndex = load<uint32_t>(ctx.state() + kStateHolder);
                const uint32_t holder = load<uint32_t>(context.address + 0xC4 + 4 * holderIndex);  // player array
                fixed = call_game<int32_t>(kOwnerCheck, holder, 3) == 0;
            }
        }
        if (fixed) {
            adjust = kFixedAdjust;
        } else {
            const int32_t ownBand = call_game<int32_t>(kDistanceBand, team, x);
            const uint32_t row = kBandAdjust + 16 * static_cast<uint32_t>(ownBand);
            const uint32_t other = ctx.team(load<int8_t>(team + kOtherSide));
            const int32_t otherBand = call_game<int32_t>(kDistanceBand, other, x);
            adjust = load<float>(row + 4 * static_cast<uint32_t>(otherBand));
        }
        // A step by the rotation, smaller for attacking teams.
        const int8_t rotation = load<int8_t>(team + kRotation);
        if (rotation == 0) {
            adjust = adjust + (load<int8_t>(team + kAttacking) == 0 ? 5.0f : 2.5f);
        } else if (rotation == 1) {
            adjust = adjust + (load<int8_t>(team + kAttacking) == 0 ? 2.5f : 0.0f);
        } else if (rotation == 2) {
            adjust = adjust + (load<int8_t>(team + kAttacking) == 0 ? 0.0f : -2.5f);
        }
    }

    constexpr float kLevelStep = 10.0f;
    constexpr int32_t kMaxLevel = 10;
    const float position = 52.5f * load<float>(team + kGoalLine) + x;
    const float value = position * load<float>(team + kScale) + adjust;
    int32_t level;
    if (static_cast<int8_t>(op_ftrc(value / kLevelStep)) < 0) {
        level = 0;
    } else if (kMaxLevel >= static_cast<int8_t>(op_ftrc(value / kLevelStep))) {
        level = static_cast<int8_t>(op_ftrc(value / kLevelStep));
    } else {
        level = kMaxLevel;
    }
    store<int8_t>(team + kLevel, static_cast<int8_t>(level));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FFC1E, team_update_level, game::player::team_update_level)
