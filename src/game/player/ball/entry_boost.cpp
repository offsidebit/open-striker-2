// Speed boosts of a ball AI record's current entry. For an open entry (or while the record waits, +308), it runs the
// lane check (sub_0c0b0a8c) when the ball's owner is known and, for one of four action descriptors and a named
// player whose object is of type 11, raises the entry speed by 40% when the named player's heading toward the
// entry's point and the record's heading (+148) are close to its team's headings. For an entry of code 8 of a
// team in mode 3 it raises the speed by 30% instead when the record's heading is within 90 degrees of the team's.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;  // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kAction = 136;      // word: pointer to the current action descriptor
constexpr uint32_t kHeading = 148;     // s16
constexpr uint32_t kLane = 236;        // u8: 2 when the lane check found a team member
constexpr uint32_t kWaiting = 308;     // word: 1 forces the open-entry case
constexpr uint32_t kBoosted = 316;     // word: set to 1 with the boost

// Entry of the ball AI record.
constexpr uint32_t kEntryX = 0, kEntryZ = 4;  // floats: the target point
constexpr uint32_t kEntrySpeed = 8;           // float
constexpr uint32_t kEntryCode = 37;           // u8: the ball action code
constexpr uint32_t kEntryPlayer = 39;         // s8: index of the player the entry is about, -2 for none

// Player, AI and team records.
constexpr uint32_t kPlayerSide = 12;     // s8
constexpr uint32_t kPlayerTeam = 14;     // s8: index of the team in the context
constexpr uint32_t kPlayerObject = 68;   // s16: index into the context's object array
constexpr uint32_t kPlayerAi = 3328;     // word
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kAiMode = 176;        // s8: 0 or 1 allow the boost
constexpr uint32_t kAiFlags = 180;       // word: bit 0 must be set
constexpr uint32_t kObjectType = 17;     // u8
constexpr uint32_t kTeamHeadingA = 88, kTeamHeadingB = 92;  // s16
constexpr uint32_t kTeamSides = 824;     // three words compared with the named player's side
constexpr uint32_t kTeamMode = 731;      // s8

// Match context.
constexpr uint32_t kContextAngle = 0, kContextOptions = 24, kContextObjects = 56, kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kOptionsMode = 10;    // u8: 5 makes the entry code irrelevant

constexpr uint32_t kOwnerKnown = 0x0C0B192A;  // player_ball_owner_is_known(record)
constexpr uint32_t kLaneCheck = 0x0C0B0A8C;   // ball_check_entry_lane(record, player)
constexpr uint32_t kBoostedActions[] = {0x0C135AE4, 0x0C135B44, 0x0C135D24, 0x0C135D84};

constexpr uint8_t kOptionsModeAny = 5, kObjectTypeBoost = 11, kCodeLate = 8;
constexpr int8_t kTeamModeLate = 3;
constexpr int32_t kNone = -2;
constexpr uint32_t kCloseHeading = 2047, kLateHeading = 20479;
constexpr float kBoost = 0x1.666666p+0f;      // game value 1.39999998
constexpr float kLateBoost = 0x1.4CCCCCp+0f;  // game value 1.29999995

// |a - b| of two 16-bit headings, as an unsigned halfword.
uint32_t heading_gap(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
}

uint32_t s16_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

void boost_speed(uint32_t entry, float factor) {
    store<float>(entry + kEntrySpeed, load<float>(entry + kEntrySpeed) * factor);
}

}  // namespace

// ball_boost_entry_speed (see the file comment).
void boost_entry_speed(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    const SavedMacl savedMacl;
    GuestFrame frame(28);  // five saved registers, the return address and MACL
    const uint32_t entry = record + kEntrySize * load<uint8_t>(record + kEntryIndex);
    const bool anyCode = load<uint8_t>(load<uint32_t>(ctx + kContextOptions) + kOptionsMode) == kOptionsModeAny;
    const bool open = (!anyCode && load<int8_t>(entry + kEntryCode) == 0) || load<uint32_t>(record + kWaiting) == 1;
    const auto team_of = [&](uint32_t someone) {
        return load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(someone + kPlayerTeam));
    };

    if (open) {
        const uint32_t action = load<uint32_t>(record + kAction);
        if (call_game<int32_t>(kOwnerKnown, record) != 0) call_game<void>(kLaneCheck, record, player);
        if (load<int8_t>(entry + kEntryPlayer) == kNone) return;
        const uint32_t object =
            load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * load<int16_t>(player + kPlayerObject));
        if (load<uint8_t>(object + kObjectType) != kObjectTypeBoost) return;
        bool listed = false;
        for (const uint32_t boosted : kBoostedActions) listed = listed || action == boosted;
        if (!listed) return;

        const uint32_t named = load<uint32_t>(ctx + kContextPlayers + 4 * load<int8_t>(entry + kEntryPlayer));
        const uint32_t namedAi = load<uint32_t>(named + kPlayerAi);
        const uint32_t team = team_of(named);
        const float dz = load<float>(entry + kEntryZ) - load<float>(named + kPlayerZ);
        const float dx = load<float>(entry + kEntryX) - load<float>(named + kPlayerX);
        const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
        const uint32_t heading = static_cast<uint16_t>(call_game<int32_t>(angleFunction, dx, dz));
        const int8_t aiMode = load<int8_t>(namedAi + kAiMode);
        const int8_t side = load<int8_t>(named + kPlayerSide);
        if (load<uint8_t>(record + kLane) == 2) return;
        if ((load<uint32_t>(namedAi + kAiFlags) & 1) == 0) return;
        const uint32_t sideByte = static_cast<uint8_t>(side);
        if (load<uint32_t>(team + kTeamSides) != sideByte && load<uint32_t>(team + kTeamSides + 4) != sideByte &&
            load<uint32_t>(team + kTeamSides + 8) != sideByte) {
            return;
        }
        const uint8_t mode = static_cast<uint8_t>(aiMode);
        if (mode != 0 && mode != 1) return;
        if (heading_gap(heading, s16_word(team + kTeamHeadingB)) >= kCloseHeading &&
            heading_gap(heading, s16_word(team + kTeamHeadingA)) >= kCloseHeading) {
            return;
        }
        if (heading_gap(s16_word(record + kHeading), s16_word(team + kTeamHeadingA)) >= kCloseHeading) return;
        boost_speed(entry, kBoost);
        store<uint32_t>(record + kBoosted, 1);
        return;
    }

    if (load<uint8_t>(entry + kEntryCode) != kCodeLate) return;
    if (load<int8_t>(team_of(player) + kTeamMode) != kTeamModeLate) return;
    if (heading_gap(s16_word(record + kHeading), s16_word(team_of(player) + kTeamHeadingA)) >= kLateHeading) return;
    boost_speed(entry, kLateBoost);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B16A6, ball_boost_entry_speed, game::player::boost_entry_speed)
