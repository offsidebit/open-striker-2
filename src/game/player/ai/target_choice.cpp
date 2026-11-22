// Choosing where a player should head for. The choice yields a point (x, z), a weight word and a mode: 9 means "no
// choice yet", 8 the player's own reference point, 2 a point of the world's per-player table, and smaller codes the
// modes the approach and prediction helpers return. Several situations pick one of the game's point tables (20-byte
// rows) and hand it to the prediction helper.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kReferencePoint = 0x0C0BCA84;  // ai_track_intercept_point(reference, player, out a, out b)
constexpr uint32_t kField78Inactive = 0x0C0E52A4;  // player_get_field78_inactive(state) -> s8 code (9: none)
constexpr uint32_t kField78Active = 0x0C0E52C2;    // player_get_field78_active(state) -> s8 code (9: none)
constexpr uint32_t kApproachChoice = 0x0C0E21C0;  // ball_approach_choice(player, heading, out word, out x, a, b; out z)
constexpr uint32_t kPredictPoint = 0x0C0E2330;    // ai_choose_drop_point(player, table, heading, out word, a, b; out x, out z)
constexpr uint32_t kWeightAdjust = 0x0C0E5058;     // ai_action_weight_adjust(player, distance) -> weight

// Point tables handed to the prediction helper.
constexpr uint32_t kTableDefault = 0x0C1637C4;
constexpr uint32_t kTableBallTeam = 0x0C1637D8;  // the ball's holder is on the player's team
constexpr uint32_t kTableObject39 = 0x0C163828;  // the world's object is of kind 39
constexpr uint32_t kTableMarkedNear = 0x0C163760;
constexpr uint32_t kTableMarkedFar = 0x0C163774;
constexpr uint32_t kTableOtherSlot = 0x0C163788;
constexpr uint32_t kTableApproach = 0x0C16379C;
constexpr uint32_t kTableByLevel = 0x0C1637EC;   // indexed by a level byte, 20-byte rows
constexpr uint32_t kTableRow = 20;

constexpr uint32_t kNoChoice = 9, kOwnPoint = 8, kWorldPoint = 2;
constexpr int32_t kNoLevel = 9;
constexpr uint32_t kNoPlayer = 0xFFFFFFFEu;

// Fields of the player.
constexpr uint32_t kPlayerSlot = 12;           // s8
constexpr uint32_t kPlayerTeam = 14;           // s8: index into MatchContext::team
constexpr uint32_t kPlayerOtherTeam = 15;      // s8
constexpr uint32_t kPlayerTablePosition = 17;  // s8: row in the world's per-player table
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;        // pointer: the AI state record

// Fields of the AI state record.
constexpr uint32_t kStateActive = 17;          // s8
constexpr uint32_t kStateLevel = 169;          // s8
constexpr uint32_t kStateRequest = 180;        // word of request bits
constexpr uint32_t kStateMarking = 217;        // s8: 1 while marking
constexpr uint32_t kStateMarked = 220;         // word: the marked player's index, -2 for none
constexpr uint32_t kStateFixed = 236;          // u8: 1 keeps the fixed point below
constexpr uint32_t kStatePoint = 524;          // x, z floats
constexpr uint32_t kStateObject = 628;         // pointer to an object whose +18 is a kind byte
constexpr uint32_t kStateKind766 = 766;        // u8
constexpr uint32_t kStateWeight = 852;         // word
constexpr uint32_t kStateFixedPoint = 892;     // x, z floats
constexpr uint32_t kStateReference = 964;      // inline reference record

// Fields of the reference record.
constexpr uint32_t kRefWeight = 2;    // u16
constexpr uint32_t kRefX = 4, kRefZ = 8;
constexpr uint32_t kRefHeading = 12;  // s16
constexpr uint32_t kRefA = 16, kRefB = 24;

// Fields of other records.
constexpr uint32_t kMatchStateMarked = 60;     // word: a player index, -2 for none
constexpr uint32_t kMatchStatePlayer = 80;     // word: a player index
constexpr uint32_t kMatchStateTeam = 88;       // word: a team index
constexpr uint32_t kWorldFlag12 = 12;          // word
constexpr uint32_t kWorldPointTable = 15140;   // inline table of 112-byte rows: x +32, z +40, weight +44
constexpr uint32_t kWorldPointRow = 112;
constexpr uint32_t kWorldHeadingRecord = 14488;  // pointer: record whose s16 at +6 is a heading
constexpr uint32_t kWorldFlag14636 = 14636;    // word
constexpr uint32_t kWorldObject = 15496;       // pointer: object whose +17 is a kind byte
constexpr uint32_t kBallMode = 125;            // u8 of the ball record
constexpr uint32_t kBallHolder = 126;          // s8 of the ball record: a player index, -2 for none
constexpr uint32_t kTeamSlot = 888;            // word of a team record
constexpr uint32_t kTeamMarked = 776;          // word of a team record: a player index
constexpr uint32_t kTeamHeading = 768;         // s16 of a team record

constexpr uint8_t kBallModeHeld = 4;
constexpr uint8_t kKind39 = 39;
constexpr uint8_t kKind766Special = 7;
constexpr uint8_t kObjectKind7 = 7;
constexpr int32_t kQuarterTurn = 16383;
constexpr int32_t kWeightMargin = 15;
constexpr float kMinSquaredDistance = 0x1.ad7f28p-24f;  // 1e-7 (0x33D6BF94)

void copy_word(uint32_t to, uint32_t from) { store<uint32_t>(to, load<uint32_t>(from)); }

uint32_t player_state(const MatchContext& match, uint32_t index) {
    return load<uint32_t>(match.player(static_cast<int32_t>(index)) + kPlayerState);
}

// The player's team index as the word the match state compares it with.
uint32_t own_team(uint32_t player) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeam)));
}

bool world_object_is_39(const MatchContext& match) {
    return load<uint8_t>(load<uint32_t>(match.world() + kWorldObject) + 17) == kKind39;
}

// Where the choice is written.
struct Output {
    uint32_t x, z, weight;
};

// The player's own reference point and weight.
void choose_reference(uint32_t reference, const Output& out) {
    copy_word(out.x, reference + kRefX);
    copy_word(out.z, reference + kRefZ);
    store<uint32_t>(out.weight, load<uint16_t>(reference + kRefWeight));
}

// The point table for a marking player: by the marked player's level, unless that level is unset or not below ours.
uint32_t marking_table(const MatchContext& match, uint32_t player, uint32_t state) {
    uint32_t marked = load<uint32_t>(state + kStateMarked);
    if (marked == kNoPlayer) {
        marked = load<uint32_t>(match.team(load<int8_t>(player + kPlayerOtherTeam)) + kTeamMarked);
    }
    const int8_t level = load<int8_t>(player_state(match, marked) + kStateLevel);
    if (level == kNoLevel || level >= static_cast<int32_t>(load<uint8_t>(state + kStateLevel))) {
        return kTableMarkedNear;
    }
    return kTableByLevel + kTableRow * static_cast<uint32_t>(static_cast<int32_t>(level));
}

// The point table for a player that is not marking: another table when the team's slot is not the player's, else by
// whether the world's heading is within a quarter turn of the other team's.
uint32_t free_table(const MatchContext& match, uint32_t player) {
    const uint32_t team = match.team(load<int8_t>(player + kPlayerTeam));
    if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot))) !=
        load<uint32_t>(team + kTeamSlot)) {
        return kTableOtherSlot;
    }
    const uint32_t headingRecord = load<uint32_t>(match.world() + kWorldHeadingRecord);
    const uint32_t otherTeam = match.team(load<int8_t>(player + kPlayerOtherTeam));
    const int32_t delta =
        static_cast<int16_t>(load<int16_t>(headingRecord + 6) - load<int16_t>(otherTeam + kTeamHeading));
    const int32_t magnitude = static_cast<uint16_t>(delta >= 0 ? delta : -delta);
    return magnitude >= kQuarterTurn ? kTableMarkedFar : kTableMarkedNear;
}

}  // namespace

// ai_choose_target_point(player, out x, out z, out weight): chooses where the player heads for and returns the mode
// of the choice (see the top of the file). A state record holding a fixed point (+236 == 1) returns that point and
// its level at once. Otherwise the reference point is brought up to date and, by the situation, the approach helper
// or the prediction helper with one of the point tables decides; a choice of mode 0 or 1 is finally weighed against
// the reference point (when it is clearly better) and the world's per-player point.
uint32_t choose_target_point(uint32_t player, uint32_t outX, uint32_t outZ, uint32_t outWeight,
                             ContextPointer context) {
    const SavedMacl savedMacl;  // the original saves and restores its caller's MACL
    constexpr uint32_t kFrameBytes = 56;  // six registers, pr, macl and six words of locals
    const GuestFrame frame(kFrameBytes);
    constexpr uint32_t kLocalOutZ = 0, kLocalA = 4, kLocalB = 8, kLocalHeading = 12, kLocalKind = 16, kLocalTable = 20;
    const MatchContext match(context);
    const Output out{outX, outZ, outWeight};

    const uint32_t state = load<uint32_t>(player + kPlayerState);
    const uint32_t reference = state + kStateReference;
    store<uint32_t>(frame[kLocalOutZ], outZ);
    store<uint32_t>(frame[kLocalTable], kTableDefault);
    uint32_t table = kTableDefault;

    const uint32_t matchState = match.state();
    uint32_t markedKind = 0;
    if (load<uint32_t>(matchState + kMatchStateMarked) != kNoPlayer) {
        markedKind = load<uint8_t>(player_state(match, load<uint32_t>(matchState + kMatchStateMarked)) + kStateKind766);
    }
    store<uint32_t>(frame[kLocalKind], markedKind);

    if (load<uint8_t>(state + kStateFixed) == 1) {
        copy_word(outX, state + kStateFixedPoint);
        copy_word(outZ, state + kStateFixedPoint + 4);
        copy_word(outWeight, state + kStateWeight);
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(state + kStateLevel)));
    }

    call_game<void>(kReferencePoint, reference, player, frame[kLocalA], frame[kLocalB]);
    const uint32_t heading = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(reference + kRefHeading)));
    store<uint16_t>(frame[kLocalHeading], static_cast<uint16_t>(heading));
    copy_word(frame[kLocalA], reference + kRefA);
    copy_word(frame[kLocalB], reference + kRefB);
    const float a = load<float>(frame[kLocalA]), b = load<float>(frame[kLocalB]);

    // The approach helper (its fifth argument, the z output, goes on the stack); mode 9 falls back to the reference.
    const auto approach = [&]() {
        const PushedWords pushed{outZ};
        return call_game<uint32_t>(kApproachChoice, player, heading, outWeight, outX, a, b);
    };

    uint32_t mode = kNoChoice;
    const uint32_t world = match.world();
    const uint32_t ball = load<uint32_t>(context.address + 20);
    bool predict = true;
    if (load<uint32_t>(world + kWorldFlag12) == 0 && markedKind != kKind766Special) {
        choose_reference(reference, out);
        mode = kOwnPoint;
        predict = false;
    } else if (load<uint32_t>(world + kWorldFlag14636) == 0 && load<uint8_t>(ball + kBallMode) == kBallModeHeld &&
               load<int8_t>(ball + kBallHolder) != -2 &&
               load<int8_t>(player + kPlayerTeam) ==
                   load<int8_t>(match.player(load<int8_t>(ball + kBallHolder)) + kPlayerTeam)) {
        table = kTableBallTeam;
    } else {
        bool useApproach = load<int8_t>(state + kStateActive) == 0;
        bool generic = useApproach;
        if (!useApproach) {
            const bool hasCode = static_cast<int8_t>(call_game<uint32_t>(kField78Inactive, state)) == kNoLevel ||
                                 static_cast<int8_t>(call_game<uint32_t>(kField78Active, state)) == kNoLevel;
            if (hasCode && (load<uint32_t>(state + kStateRequest) & 0xC) != 0) {
                if (world_object_is_39(match)) {
                    table = kTableObject39;
                } else if (load<int8_t>(state + kStateMarking) == 1) {
                    table = marking_table(match, player, state);
                } else {
                    table = free_table(match, player);
                }
            } else if (load<int8_t>(state + kStateActive) == 0 ||
                       (load<uint32_t>(state + kStateRequest) & 0x60) == 0) {
                generic = true;
            } else {
                mode = approach();
                if (static_cast<int8_t>(mode) != kNoLevel) {
                    predict = false;
                } else {
                    table = kTableApproach;
                    if (load<uint32_t>(match.state() + kMatchStateTeam) != own_team(player)) {
                        const uint32_t other = player_state(match, load<uint32_t>(match.state() + kMatchStatePlayer));
                        const int8_t level = load<int8_t>(other + kStateLevel);
                        if (level != kNoLevel &&
                            load<uint8_t>(load<uint32_t>(other + kStateObject) + 18) == kObjectKind7) {
                            if (load<int8_t>(other + kStateMarking) == 0 || world_object_is_39(match)) {
                                table = kTableByLevel + kTableRow * static_cast<uint32_t>(static_cast<int32_t>(level));
                            } else {
                                copy_word(outX, state + kStatePoint);
                                copy_word(outZ, state + kStatePoint + 4);
                                copy_word(outWeight, state + kStateWeight);
                                mode = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(state + kStateLevel)));
                            }
                        }
                    }
                }
            }
        }
        if (generic) {
            mode = approach();
            if (static_cast<int8_t>(mode) == kNoLevel) {
                choose_reference(reference, out);
                mode = kOwnPoint;
            }
            predict = false;
        }
    }
    store<uint32_t>(frame[kLocalTable], table);

    if (predict && static_cast<int8_t>(mode) == kNoLevel) {
        const PushedWords pushed{outZ, outX};
        mode = call_game<uint32_t>(kPredictPoint, player, table, heading, outWeight, a, b);
    }

    if (static_cast<int8_t>(mode) > 1) return mode;
    if (load<uint32_t>(match.state() + kMatchStateTeam) != own_team(player) &&
        (load<uint32_t>(state + kStateRequest) & 0x60) != 0) {
        return mode;
    }

    // Weigh the choice by the distance to it.
    const float dz = load<float>(player + kPlayerZ) - load<float>(outZ);
    const float dx = load<float>(player + kPlayerX) - load<float>(outX);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    const float distance = kMinSquaredDistance > squared ? 0.0f : std::sqrt(squared);
    const int32_t weight = call_game<int32_t>(kWeightAdjust, player, distance);
    if (weight - kWeightMargin > load<int32_t>(outWeight)) {
        choose_reference(reference, out);
        return kOwnPoint;
    }
    if (weight > load<int32_t>(outWeight)) {
        const int32_t position = load<int8_t>(player + kPlayerTablePosition);
        const uint32_t row = match.world() + kWorldPointTable + kWorldPointRow * static_cast<uint32_t>(position) + 32;
        copy_word(outX, row);
        copy_word(outZ, row + 8);
        copy_word(outWeight, row + 12);
        return kWorldPoint;
    }
    return mode;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E1D94, ai_choose_target_point, game::player::choose_target_point)
