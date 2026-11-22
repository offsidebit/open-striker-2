// A check run by the AI action steps of a record {actor, partner, ...} (two call sites in 0C09EB44's neighbourhood):
// 0 tells the caller to stop, 1 to carry on. The meaning of the record fields beyond what the code shows is not
// established; they are named by offset. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPickPreferred = 0x0C0E40D4;  // player_pick_preferred(number, number) -> the preferred number
constexpr uint32_t kMoveClamped = 0x0C0A2C86;    // ai_target_wins_race(record, player, 0): non-zero when it moved

// Fields of the match context and the records it points to.
constexpr uint32_t kContextWorld = 4;       // word: world record
constexpr uint32_t kContextState = 8;       // word: match state record
constexpr uint32_t kContextTeams = 76;      // words: team records indexed by a team index
constexpr uint32_t kContextPlayers = 196;   // words: the player records

constexpr uint32_t kWorldBall = 14488;      // word: ball record; its float +20 is compared with 1.111
constexpr uint32_t kWorldOwner = 14504;     // word: number of the player who owns the ball
constexpr uint32_t kBallValue = 20;         // float in the ball record
constexpr uint32_t kStateSlotPlayer = 204;  // word in the match state record: a player index, -2 for none
constexpr uint32_t kTeamCurrent = 776;      // word in a team record: index of the team's current player

// Fields of the AI record.
constexpr uint32_t kRecordActor = 0;        // word: the actor's player record
constexpr uint32_t kRecordPartner = 4;      // word: a second record; its word +180 bit 0x20 is tested
constexpr uint32_t kRecordFlag = 10;        // byte, cleared when the clamped move happens
constexpr uint32_t kRecordMode = 13;        // u8: 1 selects the larger radius
constexpr uint32_t kRecordPointX = 160, kRecordPointZ = 168;  // floats: the record's point
constexpr uint32_t kPartnerFlags = 180;     // word in the partner record

// Fields of a player record.
constexpr uint32_t kPlayerNumber = 12;      // s8
constexpr uint32_t kPlayerTeamIndex = 14;   // s8: the player's team
constexpr uint32_t kPlayerOpponents = 15;   // s8: the opposing team
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

}  // namespace

// ai_continue_check @0C09EA04: returns 1 unless the actor is the player player_pick_preferred chooses between him and his
// team's current player. Then, when the partner's flag 0x20 is set or the actor owns the ball, it returns 0 if the
// actor is close to the record's point (squared distance below 43.73 in mode 1; below 37.37 in the other modes, and
// only while the ball's float +20 is below 1.111). Otherwise, when the state's slot player (+204, not -2) belongs to
// the actor's opposing team and sub_0c0a2c86(record, him, 0) is non-zero, it clears the record's byte +10 and
// returns 0; in every other case 1.
int32_t ai_continue_check(uint32_t record, ContextPointer context) {
    constexpr uint32_t kPartnerFlagNear = 0x20;
    constexpr uint8_t kModeWide = 1;
    constexpr float kWideRadiusSquared = 0x1.5de012p+5f;    // game value 43.7344093 (0x422EF009)
    constexpr float kNarrowRadiusSquared = 0x1.2af83cp+5f;  // game value 37.3712082 (0x42157C1E)
    constexpr float kBallLimit = 0x1.1c71c6p+0f;            // game value 1.11111104 (0x3F8E38E3)
    constexpr int32_t kNoPlayer = -2;

    // Three saved registers, the return address and the word that holds the partner record.
    GuestFrame frame(20);
    const uint32_t actor = load<uint32_t>(record + kRecordActor);
    store<uint32_t>(frame[0], load<uint32_t>(record + kRecordPartner));
    const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
    const int32_t number = load<int8_t>(actor + kPlayerNumber);
    const int32_t preferred = call_game<int32_t>(kPickPreferred, static_cast<uint32_t>(number),
                                                 load<uint32_t>(team + kTeamCurrent));
    if (preferred != load<int8_t>(actor + kPlayerNumber)) return 1;

    bool near_test = (load<uint32_t>(load<uint32_t>(frame[0]) + kPartnerFlags) & kPartnerFlagNear) != 0;
    if (!near_test) {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        near_test = load<uint32_t>(world + kWorldOwner) ==
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(actor + kPlayerNumber)));
    }
    if (near_test) {
        const float dx = load<float>(record + kRecordPointX) - load<float>(actor + kPlayerX);
        const float dz = load<float>(record + kRecordPointZ) - load<float>(actor + kPlayerZ);
        const float distance_squared = dx * dx + dz * dz;   // fmac: dx * dx added to dz * dz
        if (load<uint8_t>(record + kRecordMode) == kModeWide) {
            if (kWideRadiusSquared > distance_squared) return 0;
        } else {
            const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
            if (kBallLimit > load<float>(ball + kBallValue) && kNarrowRadiusSquared > distance_squared) return 0;
        }
    }

    if (load<int32_t>(load<uint32_t>(context.address + kContextState) + kStateSlotPlayer) == kNoPlayer) return 1;
    const uint32_t slot_index = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateSlotPlayer);
    const uint32_t slot_player = load<uint32_t>(context.address + kContextPlayers + 4 * slot_index);
    if (load<int8_t>(slot_player + kPlayerTeamIndex) != load<int8_t>(actor + kPlayerOpponents)) return 1;
    if (call_game<int32_t>(kMoveClamped, record, slot_player, 0u) == 0) return 1;
    store<uint8_t>(record + kRecordFlag, 0);
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09EA04, ai_continue_check, game::player::ai_continue_check)
