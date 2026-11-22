// AI zone-entry checks (tentative names from the original analysis: ai_check_zone_entry, ai_check_goalkeeper_zone).
// Both walk the team members of a player's side (team record +8 .. +44 inclusive) that the player's mask word
// enables, take those whose pair metric (player_pair_metric) is not below 0.4 and whose profile byte +765 is one of
// the role codes 1, 2, 3, 4, 6, 7, and put them into a new state facing away from their previous position (the
// angle comes from the routine the context object's first word points to). The context object is r14.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextMasks = 40;        // pointer; one mask word per side at +320
constexpr uint32_t kContextTeams = 76;        // team records, one word per side
constexpr uint32_t kContextControls = 84;     // control records, one word per side
constexpr uint32_t kContextPlayers = 196;     // player records, one word per player index
constexpr uint32_t kMaskTable = 320;
constexpr uint32_t kWorldOwner = 14504;       // word: side that owns the ball
constexpr uint32_t kMatchSide = 60;           // word

constexpr uint32_t kTeamFirst = 8;            // word: first member index
constexpr uint32_t kTeamLast = 44;            // word: last member index
constexpr uint32_t kControlActive = 36;       // word in a control record

constexpr uint32_t kPlayerSide = 12;          // s8: index into the mask table
constexpr uint32_t kPlayerBusy = 13;          // s8
constexpr uint32_t kPlayerControl = 14;       // s8: index into the control records
constexpr uint32_t kPlayerTeam = 15;          // s8: index into the team records
constexpr uint32_t kPlayerHeading = 40;       // word: heading (low 16 bits are used)
constexpr uint32_t kPlayerHeadingRef = 44;    // word
constexpr uint32_t kPlayerPosition = 1136;    // floats x +1136, z +1144
constexpr uint32_t kPlayerPrevious = 1148;    // floats x +1148, z +1156
constexpr uint32_t kPlayerWindow = 1184;      // float
constexpr uint32_t kPlayerProfile = 3328;
constexpr uint32_t kProfileStateRecord = 628;  // pointer field and embedded record share this offset
constexpr uint32_t kProfileRole = 765;        // s8
constexpr uint32_t kRecordCentre = 116;       // float in the record at profile +628

constexpr uint32_t kDescriptorType = 17;      // byte in the descriptor
constexpr uint8_t kTypeKeeper = 16;

constexpr uint32_t kPairMetric = 0x0C07BD40;  // player_pair_metric(player, 0, out float) -> 1
constexpr uint32_t kEnterState = 0x0C07030E;  // player_enter_state(record, player, heading, code)
constexpr uint32_t kSetModeFlag = 0x0C0702D4;  // ai_release_mode_flag(player, flag)

constexpr float kMetricLimit = 0x1.999998p-2f;  // game value 0.399999976 (0x3ECCCCCC)
constexpr uint32_t kCodeTurn = 96, kCodeHold = 49;

bool is_role(uint8_t role) {
    return role == 1 || role == 2 || role == 4 || role == 6 || role == 3 || role == 7;
}

uint32_t member_mask(uint32_t ctx, uint32_t player) {
    return load<uint32_t>(load<uint32_t>(ctx + kContextMasks) + kMaskTable + 4 * load<int8_t>(player + kPlayerSide));
}

// The pair metric of `player`, left in the frame's first word by the callee.
float pair_metric(uint32_t player, uint32_t out) {
    call_game<int32_t>(kPairMetric, player, 0, out);
    return load<float>(out);
}

// Turns `member` away from its previous position into the state `code`; also sets its mode flag when its side is
// the match record's side.
void turn_member(uint32_t ctx, uint32_t member, uint32_t profile, uint32_t code) {
    const uint32_t routine = load<uint32_t>(ctx);
    const float dz = load<float>(member + kPlayerPosition + 8) - load<float>(member + kPlayerPrevious + 8);
    const float dx = load<float>(member + kPlayerPosition) - load<float>(member + kPlayerPrevious);
    const int32_t angle = static_cast<int16_t>(call_game<int32_t>(routine, dx, dz));
    call_game<void>(kEnterState, profile + kProfileStateRecord, member, static_cast<uint32_t>(angle) & 0xFFFF, code);
    if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide) == load<int8_t>(member + kPlayerSide)) {
        call_game<void>(kSetModeFlag, member, 1);
    }
}

}  // namespace

// ai_zone_entry_check @0C06FCC0: for `player` (not busy, with members enabled, metric below 0.4) turns every eligible
// member; codes 1, 2 and 6 always use state 96, codes 3, 4 and 7 use 49 when the member's window +1184 lies within
// 4 of its record's centre and the control record of the player is active, else 96. Returns 1 when any member was
// turned, else 0.
int32_t zone_entry_check(uint32_t player, ContextPointer context) {
    constexpr float kCentreMargin = 4.0f;
    const uint32_t ctx = context.address;
    GuestFrame frame(48);  // six saved registers, one float, the return address and four local words
    int32_t turned = 0;
    if (load<int8_t>(player + kPlayerBusy) != 0) return turned;
    if (member_mask(ctx, player) == 0) return turned;
    if (!(kMetricLimit > pair_metric(player, frame[0]))) return turned;

    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
    for (int32_t index = load<int32_t>(team + kTeamFirst); !(index > load<int32_t>(team + kTeamLast)); ++index) {
        if ((member_mask(ctx, player) & op_shad(1, index)) == 0) continue;
        const uint32_t member = load<uint32_t>(ctx + kContextPlayers + 4 * index);
        const uint32_t profile = load<uint32_t>(member + kPlayerProfile);
        store<int8_t>(frame[8], load<int8_t>(profile + kProfileRole));
        if (kMetricLimit > pair_metric(member, frame[0])) continue;

        const uint8_t role = static_cast<uint8_t>(load<int8_t>(frame[8]));
        if (!is_role(role)) continue;
        uint32_t code = kCodeTurn;
        if (role != 1 && role != 2 && role != 6) {
            const float window = load<float>(member + kPlayerWindow);
            const uint32_t control =
                load<uint32_t>(ctx + kContextControls + 4 * load<int8_t>(player + kPlayerControl));
            if (load<uint32_t>(control + kControlActive) != 0 &&
                !(load<float>(load<uint32_t>(profile + kProfileStateRecord) + kRecordCentre) + -kCentreMargin >
                  window) &&
                !(window > load<float>(load<uint32_t>(profile + kProfileStateRecord) + kRecordCentre) +
                               kCentreMargin)) {
                code = kCodeHold;
            }
        }
        turn_member(ctx, member, profile, code);
        turned = 1;
    }
    return turned;
}

// ai_keeper_zone_check @0C06FE5C: for a keeper (`player`'s descriptor type 16) the same walk over `partner`'s team; a member
// qualifies when its heading differs from the partner's by more than 12287, or by more than 6143 while the partner's
// side owns the ball. Every qualifying member enters state 96. Returns 1 when any member was turned, else 0.
int32_t keeper_zone_check(uint32_t player, uint32_t partner, ContextPointer context) {
    constexpr int32_t kFarHeading = 12287, kNearHeading = 6143;
    const uint32_t ctx = context.address;
    GuestFrame frame(52);  // six saved registers, one float, the return address and five local words
    int32_t turned = 0;
    if (load<uint8_t>(load<uint32_t>(player) + kDescriptorType) != kTypeKeeper) return turned;
    if (member_mask(ctx, partner) == 0) return turned;
    if (!(kMetricLimit > pair_metric(partner, frame[0]))) return turned;

    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(partner + kPlayerTeam));
    for (int32_t index = load<int32_t>(team + kTeamFirst); !(index > load<int32_t>(team + kTeamLast)); ++index) {
        if ((member_mask(ctx, partner) & op_shad(1, index)) == 0) continue;
        const uint32_t member = load<uint32_t>(ctx + kContextPlayers + 4 * index);
        const uint32_t profile = load<uint32_t>(member + kPlayerProfile);
        const int32_t difference = static_cast<int16_t>(load<uint32_t>(member + kPlayerHeading) -
                                                        load<uint32_t>(partner + kPlayerHeadingRef));
        const uint8_t role = static_cast<uint8_t>(load<int8_t>(profile + kProfileRole));
        const int32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
        const bool far = magnitude > kFarHeading;
        const bool near = magnitude > kNearHeading;
        if (kMetricLimit > pair_metric(member, frame[0])) continue;
        if (!far) {
            if (!near) continue;
            const int32_t owner = load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwner);
            if (owner != load<int8_t>(partner + kPlayerSide)) continue;
        }
        if (!is_role(role)) continue;
        turn_member(ctx, member, profile, kCodeTurn);
        turned = 1;
    }
    return turned;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06FCC0, ai_zone_entry_check, game::player::zone_entry_check)
VS2_GAME_FUNCTION(0x0C06FE5C, ai_keeper_zone_check, game::player::keeper_zone_check)
