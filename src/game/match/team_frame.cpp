// The per-frame update of one team record: a fixed sequence of team/player
// updates, then the choice of the team's two players nearest to something
// (the distance each player's record keeps at +0x9C; presumably the ball).
//
// The team record names its players by index into the match controller's
// player table (+0xC4): the range +0x08..+0x2C, and one player at +0x04. Each
// player record links (+0xD00) to a second record with the distance float
// at +0x9C and a flag byte at +0xEC.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

class TeamRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t lead_player() const { return load<int32_t>(at(0x04)); }    // the first of all players (others from +0x08)
    int32_t first_player() const { return load<int32_t>(at(0x08)); }
    int32_t last_player() const { return load<int32_t>(at(0x2C)); }
    uint32_t nearest_pair_address() const { return at(0x32C); }   // combined pick of the two nearest
    uint32_t flagged_address() const { return at(0x330); }        // combined pick of the flagged players, -2: none
};

constexpr uint32_t kPlayerNumber = 0x0C;     // s8 of a player record: its number
constexpr uint32_t kPlayerLink = 0xD00;      // word of a player record
constexpr uint32_t kLinkDistance = 0x9C;     // float of the linked record
constexpr uint32_t kLinkFlag = 0xEC;         // u8 of the linked record: 1 adds the player to the flagged pick
constexpr uint32_t kExcludedRecord = 0x14;   // context word: record whose byte at +0x7E names a player to skip
constexpr uint32_t kExcludedNumber = 0x7E;

constexpr uint32_t kComparePair = 0x0C0E40D4;    // player_pick_preferred(context, a, b): the preferred of two numbers
constexpr uint32_t kRoleCheck = 0x0C0E4B7C;      // player_role_check_0x11(context, player)
constexpr int32_t kNone = -2;

// The shared tail of match_frame_update_0c0ff0b8 (its own entry at 0C0FF376):
// scans the team's players, skipping the excluded one and those passing the
// role check, for the two smallest distances (starting from 500), and
// collects the flagged ones; stores the preferred of the two nearest and,
// when there are flagged players, the preferred of that and the flagged pick.
// The lead player (+0x04) is flagged too when its link flag is 1.
void pick_nearest_players(ContextPointer context, uint32_t teamAddress) {
    constexpr float kFarAway = 500.0f;
    const TeamRecord team(teamAddress);
    const MatchContext match(context);
    GuestFrame frame(52);   // six saved registers, pr and 24 bytes of locals

    // The original also keeps the second distance in a local; it is never read.
    int32_t nearest = team.last_player(), second = team.last_player();
    float nearestDistance = kFarAway;
    store<int32_t>(team.flagged_address(), kNone);

    const auto add_flagged = [&](int32_t number) {
        if (load<int32_t>(team.flagged_address()) == kNone) {
            store<int32_t>(team.flagged_address(), number);
        } else {
            const int32_t pick = call_game<int32_t>(kComparePair, context, load<uint32_t>(team.flagged_address()),
                                                    static_cast<uint32_t>(number));
            store<int32_t>(team.flagged_address(), pick);
        }
    };

    for (int32_t index = team.first_player(); index <= team.last_player(); ++index) {
        const uint32_t player = match.player(static_cast<uint32_t>(index));
        const uint32_t link = load<uint32_t>(player + kPlayerLink);
        const uint32_t excluded = load<uint32_t>(context.address + kExcludedRecord);
        if (load<int8_t>(player + kPlayerNumber) == load<int8_t>(excluded + kExcludedNumber)) continue;
        if (call_game<int32_t>(kRoleCheck, context, player) != 0) continue;

        const float distance = load<float>(link + kLinkDistance);
        if (nearestDistance > distance) {
            second = nearest;
            nearest = load<int8_t>(player + kPlayerNumber);
            nearestDistance = distance;
        } else if (static_cast<float>(second) > distance) {
            // The original compares the second player's number, converted to
            // a float, with the distance (not the second distance).
            second = load<int8_t>(player + kPlayerNumber);
        }
        if (load<uint8_t>(link + kLinkFlag) == 1) add_flagged(load<int8_t>(player + kPlayerNumber));
    }

    store<int32_t>(team.nearest_pair_address(), call_game<int32_t>(kComparePair, context,
                                                                   static_cast<uint32_t>(nearest),
                                                                   static_cast<uint32_t>(second)));
    if (load<int32_t>(team.flagged_address()) != kNone) {
        const int32_t pick = call_game<int32_t>(kComparePair, context, load<uint32_t>(team.flagged_address()),
                                                load<uint32_t>(team.nearest_pair_address()));
        store<int32_t>(team.nearest_pair_address(), pick);
    }

    const int32_t lead = team.lead_player();
    const uint32_t leadLink = load<uint32_t>(match.player(static_cast<uint32_t>(lead)) + kPlayerLink);
    if (load<uint8_t>(leadLink + kLinkFlag) == 1) add_flagged(lead);
}

}  // namespace

// match_frame_update_0c0ff0b8: the team's per-frame update: ball state sync,
// speed bands, ball zone, zone from motion, the players in range, position
// classification, position state, motion speed and ball distance (each a game
// function on the team), then the nearest-player pick.
void team_frame_update(ContextPointer context, uint32_t team) {
    static constexpr uint32_t kSteps[] = {
        0x0C0FF130,   // match_ball_state_sync
        0x0C0FF4D8,   // player_rebuild_zone_rankings
        0x0C0FF1A8,   // match_ball_zone_update
        0x0C0FF92E,   // team_compute_band_thresholds
        0x0C0FFA3A,   // player_update_all_in_range
        0x0C0FFB5C,   // player_classify_position
        0x0C0FFC1E,   // team_update_level
        0x0C0FFE22,   // player_calc_motion_speed
        0x0C0FF2D2,   // player_update_ball_distance
    };
    {
        GuestFrame frame(8);   // one saved register and pr
        for (const uint32_t step : kSteps) call_game(step, context, team);
    }
    // The original branches into the pick after popping its frame.
    pick_nearest_players(context, team);
}

namespace {

// Shared by sub_0c1028d8 / sub_0c104c20: for every player of the team, the
// linked record's byte at +0x79 takes the byte at +0x78 when the words at
// +0x58 and +0x5C of the context's +0x08 record are equal (0 otherwise), and
// +0x78 is cleared.
void roll_player_flags(ContextPointer context, const TeamRecord& team) {
    constexpr uint32_t kSideRecord = 0x08, kSideA = 0x58, kSideB = 0x5C;
    constexpr uint32_t kFlagNow = 0x78, kFlagBefore = 0x79;
    const MatchContext match(context);
    for (int32_t index = team.lead_player(); index <= team.last_player(); ++index) {
        const uint32_t link = load<uint32_t>(match.player(static_cast<uint32_t>(index)) + kPlayerLink);
        const uint32_t sides = load<uint32_t>(context.address + kSideRecord);
        if (load<uint32_t>(sides + kSideA) != load<uint32_t>(sides + kSideB)) {
            store<uint8_t>(link + kFlagBefore, 0);
        } else {
            store<int8_t>(link + kFlagBefore, load<int8_t>(link + kFlagNow));
        }
        store<uint8_t>(link + kFlagNow, 0);
    }
}

void fill_none(uint32_t from, uint32_t to) {
    for (uint32_t address = from; address < to; address += 4) store<int32_t>(address, kNone);
}

constexpr uint32_t kTeamUpdate = 0x0C102544;     // sub_0c102544(context, team)
constexpr uint32_t kTeamPicks = 0x284;           // two words of the team record, reset to -2

}  // namespace

// match_reset_team_selection_a: for the team named by the word at +0x24 of the context's
// +0x08 record: clears the first player event queue, rolls the players'
// flags, resets the team's two picks and words 0..4 of `selection` to -2, and
// ends in sub_0c102544.
void reset_team_selection_a(ContextPointer context, uint32_t selection) {
    constexpr uint32_t kSideRecord = 0x08, kTeamIndex = 0x24;
    constexpr uint32_t kClearQueue = 0x0C102962;   // player_event_queue_clear
    const uint32_t teamAddress =
        MatchContext(context).team(load<uint32_t>(load<uint32_t>(context.address + kSideRecord) + kTeamIndex));
    const TeamRecord team(teamAddress);
    {
        GuestFrame frame(12);   // two saved registers and pr
        call_game(kClearQueue, selection);
    }
    roll_player_flags(context, team);
    store<int32_t>(selection, kNone);
    store<int32_t>(selection + 4, kNone);
    fill_none(teamAddress + kTeamPicks, teamAddress + kTeamPicks + 8);
    fill_none(selection + 8, selection + 20);
    // The original jumps to the team update after popping its frame.
    tail_call_game(kTeamUpdate, context, teamAddress);
}

// match_reset_team_selection_b: the same for the team named by +0x1C, with the second event
// queue and words 0, 3..5 and 12..13 of `selection`.
void reset_team_selection_b(ContextPointer context, uint32_t selection) {
    constexpr uint32_t kSideRecord = 0x08, kTeamIndex = 0x1C;
    constexpr uint32_t kClearQueue = 0x0C104CB8;   // player_event_queue2_clear
    const uint32_t teamAddress =
        MatchContext(context).team(load<uint32_t>(load<uint32_t>(context.address + kSideRecord) + kTeamIndex));
    const TeamRecord team(teamAddress);
    {
        GuestFrame frame(12);   // two saved registers and pr
        call_game(kClearQueue, selection);
    }
    roll_player_flags(context, team);
    store<int32_t>(selection, kNone);
    fill_none(selection + 12, selection + 24);
    fill_none(selection + 48, selection + 56);
    fill_none(teamAddress + kTeamPicks, teamAddress + kTeamPicks + 8);
    tail_call_game(kTeamUpdate, context, teamAddress);
}

// match_set_team_speeds: for the two teams named by the bytes at +0x0E and +0x0F of
// `record`, sets the speed of each team's eleven players (their linked
// records) with player_set_speed(link, team slot 0/1, value), the value being
// the first team's byte at +0x2B0.
void set_team_speeds(ContextPointer context, uint32_t record) {
    constexpr uint32_t kSetSpeed = 0x0C0C9388;    // player_set_speed(context, link, slot, value)
    constexpr uint32_t kFirstTeam = 0x0E, kSecondTeam = 0x0F, kSpeedValue = 0x2B0;
    constexpr uint32_t kPlayers = 11;
    const MatchContext match(context);
    const uint32_t first = match.team(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kFirstTeam))));
    const uint32_t second = match.team(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kSecondTeam))));
    const uint32_t value = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(first + kSpeedValue)));
    const auto link = [&](uint32_t team, uint32_t i) {
        const uint32_t index = load<uint32_t>(team + 4 + 4 * i);
        return load<uint32_t>(match.player(index) + kPlayerLink);
    };
    GuestFrame frame(28);   // six saved registers and pr
    for (uint32_t i = 0; i < kPlayers; ++i) {
        call_game(kSetSpeed, context, link(first, i), 0u, value);
        call_game(kSetSpeed, context, link(second, i), 1u, value);
    }
}

// match_action_code_value: a value per action code 181..201 (45, 50, 55, 60 or 65; 0 for
// other codes).
float action_code_value(uint32_t code) {
    static constexpr float kValues[] = {50, 50, 60, 60, 60, 50, 45, 55, 60, 55, 45,
                                        60, 60, 60, 65, 65, 60, 60, 60, 60, 60};
    constexpr uint32_t kFirstCode = 181;
    const uint32_t index = code - kFirstCode;
    return index < sizeof kValues / sizeof kValues[0] ? kValues[index] : 0.0f;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0FF0B8, match_frame_update_0c0ff0b8, game::match::team_frame_update)
VS2_GAME_FUNCTION(0x0C1028D8, match_reset_team_selection_a, game::match::reset_team_selection_a)
VS2_GAME_FUNCTION(0x0C104C20, match_reset_team_selection_b, game::match::reset_team_selection_b)
VS2_GAME_FUNCTION(0x0C0708A8, match_set_team_speeds, game::match::set_team_speeds)
VS2_GAME_FUNCTION(0x0C070A22, match_action_code_value, game::match::action_code_value)
