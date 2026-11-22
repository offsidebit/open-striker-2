// Team-level zone bookkeeping: the distance-band thresholds, the per-player band/zone bytes and their counters, the
// ball and target classification, and the choice and refresh of the team's target slot.
//
// The record handled here is the one the zone routines (player_distance_band, player_extent_band,
// player_combined_zone, player_classify_point) take as their first argument: its s8 +0x00 and +0x01 index the
// counter rows and the match context's team array, +0x04 and +0x2C are the first and last player numbers of the team.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Zone routines (first argument: the team record).
constexpr uint32_t kDistanceBand = 0x0C1003FC;   // player_distance_band(team, distance) -> 0..3
constexpr uint32_t kExtentBand = 0x0C100456;     // player_extent_band(team, distance) -> 0..3
constexpr uint32_t kCombinedZone = 0x0C1004C0;   // player_combined_zone(team, x, z) -> 0..3
constexpr uint32_t kClassifyPoint = 0x0C100564;  // player_classify_point(team, x, z) -> one flag bit
constexpr uint32_t kClearCounters = 0x0C0FFB1E;  // player_clear_flags_0x2d0(team)
constexpr uint32_t kSearchTarget = 0x0C1010F0;   // player_search_target_slot(team) -> slot
constexpr uint32_t kIsSwitchCandidate = 0x0C0FF904;  // player_is_switch_candidate(byte*) -> 0/1

constexpr uint32_t kTeamOwnRow = 0x00;      // s8: counter row of the team
constexpr uint32_t kTeamOtherIndex = 0x01;  // s8: index of the opposing team in the match context
constexpr uint32_t kTeamFirstPlayer = 0x04, kTeamLastPlayer = 0x2C;  // words: player numbers
constexpr uint32_t kTeamModeBeyond = 0x3C, kTeamModeWithin = 0x3D;   // mode bytes, see player_distance_band
constexpr uint32_t kTeamSlotScale = 0x40;   // floats, one per slot
constexpr uint32_t kTeamCounters = 0x2D0;   // two rows of four byte counters, indexed by band

constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;  // floats of a player
constexpr uint32_t kAiInactive = 0x0F;      // s8 in the AI record: 1 leaves the player out

constexpr uint32_t kWorldBall = 0x3898;             // world word: the ball object
constexpr uint32_t kBallX = 0x08, kBallZ = 0x10;    // floats of the ball object
constexpr uint32_t kWorldTargetX = 0x3964, kWorldTargetZ = 0x3968;  // floats of the world record

constexpr uint32_t kNoneWord = 0xFFFFFFFE;  // -2

// The mode byte that goes with a comparison result: +0x3C when the value is beyond the limit, else +0x3D.
int32_t mode_byte(uint32_t team, bool beyond) { return load<int8_t>(team + (beyond ? kTeamModeBeyond : kTeamModeWithin)); }

// Increments the byte counter at `row` + band.
void count_band(uint32_t row, int32_t band) {
    const uint32_t counter = row + static_cast<uint32_t>(band);
    store<uint8_t>(counter, static_cast<uint8_t>(load<int8_t>(counter) + 1));
}

}  // namespace

// Computes the three distance-band thresholds (+0x2C0, +0x2C4, +0x2C8) that player_distance_band compares with, from
// the centre of the two values at +0x344/+0x364 and the extents +0x48/+0x4C (scaled by 12.0233326 around the centre,
// and by 52.5). The mode bytes decide the layout: mode 2 on the far side puts the bands below the centre, mode 3 on
// the near side above it; otherwise the thresholds are low, centre, high. Also copies +0x370 to +0x2CC.
void team_compute_band_thresholds(uint32_t team) {
    constexpr uint32_t kCentreA = 0x344, kCentreB = 0x364;
    constexpr uint32_t kExtentLow = 0x48, kExtentHigh = 0x4C;
    constexpr uint32_t kThresholds = 0x2C0;  // three floats
    constexpr uint32_t kCopySource = 0x370, kCopyTarget = 0x2CC;
    constexpr float kTwo = 2.0f, kFour = 4.0f, kFieldScale = 52.5f;
    const float kExtentScale = float_from_bits(0x41405F92);  // 12.0233326
    constexpr int32_t kModeBelow = 2, kModeAbove = 3;

    const float centre = (load<float>(team + kCentreA) + load<float>(team + kCentreB)) / kTwo;
    const float extentLow = load<float>(team + kExtentLow);
    const float extentHigh = load<float>(team + kExtentHigh);
    const float scaledLow = extentLow * kFieldScale;
    const float scaledHigh = extentHigh * kFieldScale;
    const float high = kExtentScale * extentHigh + centre;
    const float low = kExtentScale * extentLow + centre;
    store<uint32_t>(team + kCopyTarget, load<uint32_t>(team + kCopySource));

    const uint32_t first = team + kThresholds, second = first + 4, third = first + 8;
    if (mode_byte(team, high > 0.0f) == kModeBelow) {
        const float half = scaledLow / kTwo;
        store<float>(third, 0.0f);
        if (mode_byte(team, low > half) == kModeBelow) {
            store<float>(second, scaledLow / kFour);
            store<float>(first, half);
        } else {
            store<float>(second, low / kTwo);
            store<float>(first, low);
        }
        return;
    }
    if (mode_byte(team, low > 0.0f) == kModeAbove) {
        const float half = scaledHigh / kTwo;
        store<float>(first, 0.0f);
        if (mode_byte(team, high > half) == kModeAbove) {
            store<float>(second, scaledHigh / kFour);
            store<float>(third, half);
        } else {
            store<float>(second, high / kTwo);
            store<float>(third, high);
        }
        return;
    }
    store<float>(first, low);
    store<float>(second, centre);
    store<float>(third, high);
}

// Clears the band counters and recomputes, for each active player of the team, its point class (AI +0xB4), distance
// band (+0xB0), extent band (+0xB1) and combined zone (+0xB2), counting the distance bands in the team's own counter
// row. The opposing team's active players are counted (distance band of their x) in the row of the opposing index.
void team_update_player_zones(uint32_t team, ContextPointer context) {
    constexpr uint32_t kAiPointClass = 0xB4;  // word
    constexpr uint32_t kAiDistanceBand = 0xB0, kAiExtentBand = 0xB1, kAiZone = 0xB2;
    constexpr uint32_t kRowSize = 4;
    constexpr uint32_t kFrameBytes = 28;      // r8-r13 and pr
    const MatchContext ctx(context);
    const uint32_t opponents = ctx.team(load<int8_t>(team + kTeamOtherIndex));
    const GuestFrame frame(kFrameBytes);
    call_game<void>(kClearCounters, team);

    for (int32_t number = static_cast<int32_t>(load<uint32_t>(team + kTeamFirstPlayer));
         number <= static_cast<int32_t>(load<uint32_t>(team + kTeamLastPlayer)); ++number) {
        const uint32_t player = ctx.player(number);
        const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
        if (load<int8_t>(ai + kAiInactive) == 1) continue;
        store<uint32_t>(ai + kAiPointClass, call_game<uint32_t>(kClassifyPoint, team, load<float>(player + kPositionX),
                                                                 load<float>(player + kPositionZ)));
        store<uint8_t>(ai + kAiDistanceBand,
                       static_cast<uint8_t>(call_game<int32_t>(kDistanceBand, team, load<float>(player + kPositionX))));
        store<uint8_t>(ai + kAiExtentBand,
                       static_cast<uint8_t>(call_game<int32_t>(kExtentBand, team, load<float>(player + kPositionX))));
        store<uint8_t>(ai + kAiZone, static_cast<uint8_t>(call_game<int32_t>(kCombinedZone, team,
                                                                              load<float>(player + kPositionX),
                                                                              load<float>(player + kPositionZ))));
        const uint32_t row = team + kTeamCounters + kRowSize * static_cast<uint32_t>(load<int8_t>(team + kTeamOwnRow));
        count_band(row, load<int8_t>(ai + kAiDistanceBand));
    }

    for (int32_t number = static_cast<int32_t>(load<uint32_t>(opponents + kTeamFirstPlayer));
         number <= static_cast<int32_t>(load<uint32_t>(opponents + kTeamLastPlayer)); ++number) {
        const uint32_t player = ctx.player(number);
        const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
        if (load<int8_t>(ai + kAiInactive) == 1) continue;
        const uint32_t row =
            team + kTeamCounters + kRowSize * static_cast<uint32_t>(load<int8_t>(team + kTeamOtherIndex));
        const int32_t band = call_game<int32_t>(kDistanceBand, team, load<float>(player + kPositionX));
        count_band(row, band);
    }
}

// Classifies the ball (bytes +0x2D8..+0x2DA, class word +0x2E0) and the world's target point (+0x2DB..+0x2DD, class
// word +0x2E4) against the team: distance band and extent band of the x coordinate, combined zone and point class of
// (x, z).
void team_classify_ball_and_target(uint32_t team, ContextPointer context) {
    constexpr uint32_t kBallBands = 0x2D8, kTargetBands = 0x2DB;  // distance band, extent band, zone
    constexpr uint32_t kBallClass = 0x2E0, kTargetClass = 0x2E4;
    constexpr uint32_t kFrameBytes = 20;                         // r13, pr and 12 bytes of locals
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const auto ball = [&]() { return load<uint32_t>(ctx.world() + kWorldBall); };

    store<uint8_t>(team + kBallBands + 0,
                   static_cast<uint8_t>(call_game<int32_t>(kDistanceBand, team, load<float>(ball() + kBallX))));
    store<uint8_t>(team + kBallBands + 1,
                   static_cast<uint8_t>(call_game<int32_t>(kExtentBand, team, load<float>(ball() + kBallX))));
    uint32_t object = ball();
    store<uint8_t>(team + kBallBands + 2, static_cast<uint8_t>(call_game<int32_t>(
                                              kCombinedZone, team, load<float>(object + kBallX),
                                              load<float>(object + kBallZ))));
    object = ball();
    store<uint32_t>(team + kBallClass,
                    call_game<uint32_t>(kClassifyPoint, team, load<float>(object + kBallX), load<float>(object + kBallZ)));

    store<uint8_t>(team + kTargetBands + 0, static_cast<uint8_t>(call_game<int32_t>(
                                                kDistanceBand, team, load<float>(ctx.world() + kWorldTargetX))));
    store<uint8_t>(team + kTargetBands + 1, static_cast<uint8_t>(call_game<int32_t>(
                                                kExtentBand, team, load<float>(ctx.world() + kWorldTargetX))));
    uint32_t world = ctx.world();
    store<uint8_t>(team + kTargetBands + 2, static_cast<uint8_t>(call_game<int32_t>(
                                                kCombinedZone, team, load<float>(world + kWorldTargetX),
                                                load<float>(world + kWorldTargetZ))));
    world = ctx.world();
    store<uint32_t>(team + kTargetClass, call_game<uint32_t>(kClassifyPoint, team, load<float>(world + kWorldTargetX),
                                                             load<float>(world + kWorldTargetZ)));
}

// Chooses the team's candidate player number (+0x334). With +0x7C clear it is the player of slot +0x180 (through the
// slot-to-player bytes at +0x183, slot codes being slot + 47), unless +0x14F is 4: then of the players of slots +0x17F
// and +0x181 it takes the first unless the second's AI value +0xF8 is not greater. With +0x7C set it is +0x9F, unless
// +0x80 is 4: then the same choice between the players +0x9E and +0xA0.
void team_select_candidate(uint32_t team, ContextPointer context) {
    constexpr uint32_t kMode = 0x7C;           // s8
    constexpr uint32_t kSlotPlayers = 0x183;   // bytes: player number per slot
    constexpr uint32_t kSlotCodes = 0x17E;     // bytes: +1, +2 and +3 are slot codes (slot + 47)
    constexpr uint32_t kPairSwitchA = 0x14F, kPairSwitchB = 0x80;  // s8: 4 selects the comparison
    constexpr uint32_t kDirectB = 0x9F;        // s8 player number
    constexpr uint32_t kPairB = 0x9D;          // +1 and +3: player numbers compared
    constexpr uint32_t kAiValue = 0xF8;        // float in the AI record
    constexpr uint32_t kCandidate = 0x334;     // word result
    constexpr int8_t kCompare = 4;
    constexpr int32_t kSlotCodeBase = 47;
    const MatchContext ctx(context);
    const auto ai_of = [&](int32_t number) { return load<uint32_t>(ctx.player(number) + Player::kTeamPointer); };
    // The first player unless the second one's value is not greater.
    const auto pick = [&](int32_t first, int32_t second) {
        const float firstValue = load<float>(ai_of(first) + kAiValue);
        const float secondValue = load<float>(ai_of(second) + kAiValue);
        return secondValue > firstValue ? first : second;
    };
    const auto slot_player = [&](uint32_t codeOffset) {
        const int32_t slot = load<int8_t>(team + kSlotCodes + codeOffset) - kSlotCodeBase;
        return static_cast<int32_t>(load<int8_t>(team + kSlotPlayers + static_cast<uint32_t>(slot)));
    };

    int32_t candidate;
    if (load<int8_t>(team + kMode) == 0) {
        if (load<int8_t>(team + kPairSwitchA) != kCompare) {
            candidate = slot_player(2);
        } else {
            const int32_t first = slot_player(1);
            const int32_t second = slot_player(3);
            candidate = pick(first, second);
        }
    } else if (load<int8_t>(team + kPairSwitchB) != kCompare) {
        candidate = load<int8_t>(team + kDirectB);
    } else {
        const int32_t first = load<int8_t>(team + kPairB + 1);
        const int32_t second = load<int8_t>(team + kPairB + 3);
        candidate = pick(first, second);
    }
    store<uint32_t>(team + kCandidate, static_cast<uint32_t>(candidate));
}

// Refreshes the team's target slot (+0x278, previous value kept in +0x27C). It is dropped (-2) when the world's state
// byte is 2, the opposing team's +0x328 is clear, or the slot at +0x280 is a switch candidate; searched for
// (sub_0c1010f0) when there is none; and otherwise dropped only when the slot owning the ball's z (slot scale x 20.1,
// against +0x3A/+0x3B) is the +0x280 slot but the slot owning the world's target z (scale x 29.2 / 2) is not.
void team_update_target_slot(uint32_t team, ContextPointer context) {
    constexpr uint32_t kTarget = 0x278, kPreviousTarget = 0x27C, kCurrentSlot = 0x280;
    constexpr uint32_t kSlotBeyond = 0x3A, kSlotWithin = 0x3B;  // s8 slot numbers
    constexpr uint32_t kTeamGate = 0x328;                         // word in the opposing team record
    constexpr uint32_t kWorldState = 0x00;                        // s8
    constexpr int8_t kStateIdle = 2;
    constexpr float kTwo = 2.0f;
    const float kBallScale = float_from_bits(0x41A0CCCC);         // 20.0999985
    const float kTargetScale = float_from_bits(0x41E99998);       // 29.1999969
    constexpr uint32_t kFrameBytes = 12;                          // r12, r13 and pr
    const MatchContext ctx(context);
    store<uint32_t>(team + kPreviousTarget, load<uint32_t>(team + kTarget));

    const auto drop = [&]() { store<uint32_t>(team + kTarget, kNoneWord); };
    if (load<int8_t>(ctx.world() + kWorldState) == kStateIdle) return drop();
    if (load<uint32_t>(ctx.team(load<int8_t>(team + kTeamOtherIndex)) + kTeamGate) == 0) return drop();
    const GuestFrame frame(kFrameBytes);
    if (load<uint32_t>(team + kTarget) == kNoneWord) {
        store<uint32_t>(team + kTarget, call_game<uint32_t>(kSearchTarget, team));
        return;
    }
    if (load<uint32_t>(team + kTarget) == kNoneWord) return;
    const uint32_t slot = load<uint32_t>(team + kCurrentSlot);
    if (call_game<int32_t>(kIsSwitchCandidate, team) == 1) return drop();

    const uint32_t ball = load<uint32_t>(ctx.world() + kWorldBall);
    const float ballLimit = load<float>(team + kTeamSlotScale + 4 * slot) * kBallScale;
    const bool ballBeyond = load<float>(ball + kBallZ) > ballLimit;
    const int32_t ballSlot = load<int8_t>(team + (ballBeyond ? kSlotBeyond : kSlotWithin));
    if (static_cast<uint32_t>(ballSlot) != slot) return;
    const float targetLimit = load<float>(team + kTeamSlotScale + 4 * slot) * kTargetScale / kTwo;
    const bool targetBeyond = load<float>(ctx.world() + kWorldTargetZ) > targetLimit;
    const int32_t targetSlot = load<int8_t>(team + (targetBeyond ? kSlotBeyond : kSlotWithin));
    if (static_cast<uint32_t>(targetSlot) == slot) return;
    drop();
}

// Takes one sample of the ball against the team at index +0x01: counts it (+0x3A4), stores that team's distance band
// of the ball's x (+0x398) and marks the sample valid (+0x394).
void team_record_band_sample(uint32_t team, ContextPointer context) {
    constexpr uint32_t kSamples = 0x3A4, kSampleBand = 0x398, kSampleValid = 0x394;
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    const MatchContext ctx(context);
    store<uint32_t>(team + kSamples, load<uint32_t>(team + kSamples) + 1);
    const float ballX = load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallX);
    const uint32_t other = ctx.team(load<int8_t>(team + kTeamOtherIndex));
    const GuestFrame frame(kFrameBytes);
    store<uint8_t>(team + kSampleBand, static_cast<uint8_t>(call_game<int32_t>(kDistanceBand, other, ballX)));
    store<uint32_t>(team + kSampleValid, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FF92E, team_compute_band_thresholds, game::player::team_compute_band_thresholds)
VS2_GAME_FUNCTION(0x0C0FFA3A, player_update_all_in_range, game::player::team_update_player_zones)
VS2_GAME_FUNCTION(0x0C0FFB5C, player_classify_position, game::player::team_classify_ball_and_target)
VS2_GAME_FUNCTION(0x0C100780, team_select_candidate, game::player::team_select_candidate)
VS2_GAME_FUNCTION(0x0C101014, team_update_target_slot, game::player::team_update_target_slot)
VS2_GAME_FUNCTION(0x0C10068C, team_record_band_sample, game::player::team_record_band_sample)
