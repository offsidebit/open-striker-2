// Row positions of a play set-up: every player's AI record gets the index of its place in an 11-place row (+18), and
// the teams name the players of two chosen places (+792 / +796).
//
// The record handed in names the team that plays it (u8 +8) and the other team (u8 +9); its float +32 decides which
// side of the team is used. A team record lists its players at +4 (words, player numbers), maps formation places to
// that list at +347 (s8 per place) and selects its row of the two place tables at +284 (s8, the formation index).
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordTeam = 8, kRecordOtherTeam = 9;  // u8: team indices
constexpr uint32_t kRecordSide = 32;                        // float: > 0 selects the first side byte
constexpr uint32_t kTeamSideA = 58, kTeamSideB = 59;        // s8: non-zero selects the second place table
constexpr uint32_t kTeamPlayers = 4;                        // words: player numbers
constexpr uint32_t kTeamFormation = 284;                    // s8: row of the place tables
constexpr uint32_t kTeamPlaceMap = 347;                     // s8 per place: index into the player list
constexpr uint32_t kTeamFirstChosen = 792, kTeamSecondChosen = 796;  // words: player numbers
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiRowPosition = 18;                     // u8: place index in the row

constexpr uint32_t kPlaceTableA = 0x0C16DE8C, kPlaceTableB = 0x0C16DF1B;  // rows of 11 place bytes
constexpr uint32_t kRowLength = 11;
constexpr uint32_t kRowPlace3 = 3, kRowPlace5 = 5;  // the two row entries the choice works with
constexpr uint32_t kCtxOptions = 12, kOptionsSides = 36, kSideEntrySize = 36, kSideKind = 8;
constexpr uint32_t kChosenTable = 0x0C16E68C;  // two bytes per side kind: player-list index of the first chosen
constexpr int32_t kTeamCount = 2;

uint32_t row_of(uint32_t team, bool secondTable) {
    const int32_t formation = load<int8_t>(team + kTeamFormation);
    const uint32_t table = secondTable ? kPlaceTableB : kPlaceTableA;
    return table + static_cast<uint32_t>(formation * static_cast<int32_t>(kRowLength));
}

// The player-list word of entry `index` (an s8 or u8 value used as a signed word index).
uint32_t listed_player(uint32_t team, int32_t index) {
    return load<uint32_t>(team + kTeamPlayers + 4 * static_cast<uint32_t>(index));
}

uint32_t ai_of(const MatchContext& ctx, uint32_t number) {
    return load<uint32_t>(ctx.player(static_cast<int32_t>(number)) + kPlayerAi);
}

}  // namespace

// The playing team's row (place table A or B by the side byte the record's float +32 picks, row by the formation)
// gives each of its players its row position; the other team's players get their list positions. The first chosen
// player is the list entry the table at 0C16E68C names for the side kind of the playing team's option entry (and the
// place table used). Unless that is the row's place-5 player, the two trade row positions. The second chosen player
// is the row's place-3 player - or the place-5 player when the first chosen is the place-3 one. The playing team
// stores the two chosen players at +792 / +796; the other team stores the player at its own row's place 3 at +796.
void team_assign_row_positions(uint32_t record, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<uint8_t>(record + kRecordTeam));
    const int8_t side = load<float>(record + kRecordSide) > 0.0f ? load<int8_t>(team + kTeamSideA)
                                                                 : load<int8_t>(team + kTeamSideB);
    const bool secondTable = side != 0;
    const uint32_t row = row_of(team, secondTable);
    const uint32_t placeMap = team + kTeamPlaceMap;
    const int8_t place5 = load<int8_t>(placeMap + load<uint8_t>(row + kRowPlace5));
    int8_t place3 = load<int8_t>(placeMap + load<uint8_t>(row + kRowPlace3));
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions) + kOptionsSides;
    const int32_t sideKind =
        load<int8_t>(options + kSideEntrySize * static_cast<uint32_t>(load<uint8_t>(record + kRecordTeam)) + kSideKind);
    const uint8_t chosen = load<uint8_t>(kChosenTable + 2 * static_cast<uint32_t>(sideKind) +
                                         static_cast<uint32_t>(secondTable ? 1 : 0));

    for (uint32_t i = 0; i < kRowLength; ++i) {
        const int8_t listIndex = load<int8_t>(placeMap + load<uint8_t>(row + i));
        store<uint8_t>(ai_of(ctx, listed_player(team, listIndex)) + kAiRowPosition, static_cast<uint8_t>(i));
    }
    for (uint32_t i = 0; i < kRowLength; ++i) {
        const uint32_t other = ctx.team(load<uint8_t>(record + kRecordOtherTeam));
        store<uint8_t>(ai_of(ctx, listed_player(other, static_cast<int32_t>(i))) + kAiRowPosition,
                       static_cast<uint8_t>(i));
    }

    const uint8_t place3Index = static_cast<uint8_t>(place3);
    if (chosen == place3Index || chosen != static_cast<uint8_t>(place5)) {
        const uint32_t place5Ai = ai_of(ctx, listed_player(team, static_cast<uint8_t>(place5)));
        uint32_t chosenAi;
        if (chosen == place3Index) {
            chosenAi = ai_of(ctx, listed_player(team, place3Index));
            place3 = place5;
        } else {
            chosenAi = ai_of(ctx, listed_player(team, chosen));
        }
        const uint8_t place5Position = load<uint8_t>(place5Ai + kAiRowPosition);
        const uint8_t chosenPosition = load<uint8_t>(chosenAi + kAiRowPosition);
        store<uint8_t>(chosenAi + kAiRowPosition, place5Position);
        store<uint8_t>(place5Ai + kAiRowPosition, chosenPosition);
    }

    const uint32_t secondChosen = static_cast<uint8_t>(place3);
    for (int32_t index = 0; index < kTeamCount; ++index) {
        const uint32_t each = ctx.team(index);
        if (load<uint8_t>(record + kRecordTeam) == static_cast<uint32_t>(index)) {
            store<uint32_t>(each + kTeamFirstChosen, listed_player(each, chosen));
            store<uint32_t>(each + kTeamSecondChosen, listed_player(each, static_cast<int32_t>(secondChosen)));
        } else {
            const uint32_t otherRow = row_of(each, secondTable);
            const int8_t place = load<int8_t>(each + kTeamPlaceMap + load<uint8_t>(otherRow + kRowPlace3));
            store<uint32_t>(each + kTeamSecondChosen, listed_player(each, place));
        }
    }
}

// Chooses players by the zone of the record's position along the pitch (float +28). The zone is 0..3 for the first
// of the bands 26.25 (times the reference team's float +76), 13.125, 26.25 and 39.375 (times its float +72) whose
// band byte (+60 when the record is beyond the band, +61 within it) is 3, and 4 when none is; the reference team is
// the record's word +0. For the playing team (u8 +8) the zone picks three places of its 4-byte zone row (formation
// +284; table A or B by the side byte the record's float +32 picks): the first is stored at +792 (the list entries
// 7, 9 and 5 replace the three when the options record's team byte +35 is the playing team), the other two become the
// record's bytes +80/+81 (in either order by the side byte; one replaces the other when the team's 36.07 band bytes
// say so), and +796 takes +81 when the record's halfword +60 is below +62, else +80. The other team stores at +796
// the player of the zone row's place the zone selects.
void team_choose_zone_players(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordReference = 0;     // word: a team record
    constexpr uint32_t kRecordX = 28;            // float: position along the pitch
    constexpr uint32_t kRecordGapA = 60, kRecordGapB = 62;  // s16
    constexpr uint32_t kRecordFirst = 80, kRecordSecond = 81;  // u8: player numbers
    constexpr uint32_t kTeamDirection = 72, kTeamDirectionNear = 76;  // floats
    constexpr uint32_t kTeamBandBeyond = 60, kTeamBandWithin = 61;    // s8
    constexpr uint32_t kOptionsTeam = 35;        // s8 in the options record
    constexpr uint32_t kZoneRowsA = 0x0C16DE24, kZoneRowsB = 0x0C16DE58;  // 4 place bytes per formation
    constexpr float kHalfBand = 13.125f, kBand = 26.25f, kFarBand = 39.375f, kAreaBand = 36.07f;
    constexpr int8_t kZoneMarker = 3, kSecondMarker = 2;
    constexpr int32_t kForcedFirst = 7, kForcedSecond = 9, kForcedThird = 5;

    const MatchContext ctx(context);
    // The side byte of `team` for the record being beyond `limit` along the pitch.
    const auto band_code = [record](uint32_t team, float limit) {
        return load<float>(record + kRecordX) > limit ? load<int8_t>(team + kTeamBandBeyond)
                                                      : load<int8_t>(team + kTeamBandWithin);
    };
    const auto side_byte = [record](uint32_t team) {
        return load<float>(record + kRecordSide) > 0.0f ? load<int8_t>(team + kTeamSideA)
                                                        : load<int8_t>(team + kTeamSideB);
    };

    const uint32_t reference = load<uint32_t>(record + kRecordReference);
    int32_t zone;
    if (band_code(reference, load<float>(reference + kTeamDirectionNear) * kBand) == kZoneMarker) zone = 0;
    else if (band_code(reference, load<float>(reference + kTeamDirection) * kHalfBand) == kZoneMarker) zone = 1;
    else if (band_code(reference, load<float>(reference + kTeamDirection) * kBand) == kZoneMarker) zone = 2;
    else if (band_code(reference, load<float>(reference + kTeamDirection) * kFarBand) == kZoneMarker) zone = 3;
    else zone = 4;

    for (int32_t index = 0; index < kTeamCount; ++index) {
        const uint32_t team = ctx.team(index);
        const uint32_t formationOffset = 4 * static_cast<uint32_t>(load<uint8_t>(team + kTeamFormation));
        const uint32_t placeMap = team + kTeamPlaceMap;
        const auto place = [placeMap](uint32_t row, uint32_t column) {
            return static_cast<int32_t>(load<int8_t>(placeMap + load<uint8_t>(row + column)));
        };
        if (load<uint8_t>(record + kRecordTeam) != static_cast<uint32_t>(index)) {
            const uint32_t row = (side_byte(team) == 1 ? kZoneRowsA : kZoneRowsB) + formationOffset;
            const uint32_t column = zone == 0 ? 3 : (zone == 1 || zone == 2) ? 2 : 1;
            store<uint32_t>(team + kTeamSecondChosen, listed_player(team, place(row, column)));
            continue;
        }

        const uint32_t row = (side_byte(team) == 0 ? kZoneRowsA : kZoneRowsB) + formationOffset;
        int32_t first, second, third;
        if (zone == 0 || zone == 1) {
            first = place(row, 1);
            second = place(row, 2);
            third = place(row, 0);
        } else if (zone == 2 || zone == 3) {
            first = place(row, 1);
            second = place(row, 3);
            third = place(row, 2);
        } else {
            first = place(row, 2);
            second = place(row, 3);
            third = place(row, 1);
        }
        if (load<int8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsTeam) ==
            load<int8_t>(record + kRecordTeam)) {
            first = kForcedFirst;
            third = kForcedSecond;
            second = kForcedThird;
        }
        store<uint32_t>(team + kTeamFirstChosen, listed_player(team, first));

        if (band_code(team, load<float>(team + kTeamDirectionNear) * kAreaBand) == kZoneMarker) {
            second = third;
        } else if (band_code(team, load<float>(team + kTeamDirection) * kAreaBand) == kSecondMarker) {
            third = second;
        }
        if (side_byte(team) == 0) {
            store<uint8_t>(record + kRecordFirst, static_cast<uint8_t>(listed_player(team, second)));
            store<uint8_t>(record + kRecordSecond, static_cast<uint8_t>(listed_player(team, third)));
        } else {
            store<uint8_t>(record + kRecordFirst, static_cast<uint8_t>(listed_player(team, third)));
            store<uint8_t>(record + kRecordSecond, static_cast<uint8_t>(listed_player(team, second)));
        }
        const int16_t gap = static_cast<int16_t>(load<int16_t>(record + kRecordGapA) - load<int16_t>(record + kRecordGapB));
        store<uint32_t>(team + kTeamSecondChosen,
                        gap < 0 ? load<uint8_t>(record + kRecordSecond) : load<uint8_t>(record + kRecordFirst));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F1468, team_assign_row_positions, game::player::team_assign_row_positions)
VS2_GAME_FUNCTION(0x0C0F0CEE, team_choose_zone_players, game::player::team_choose_zone_players)
