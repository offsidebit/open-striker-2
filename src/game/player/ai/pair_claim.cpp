// The AI's decision whether player A should claim (1) or contest (2) the ball against player B, from the angle
// between them, B's cell classification and the role table entry of B's team state. Fields of the context (r14) and
// of the records are named by offset because their purpose has not been established beyond what is used here.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClassifyPoint = 0x0C100564;   // player_classify_point(side, x, z): class bits
constexpr uint32_t kProbeCell = 0x0C100360;       // player_probe_cell(side, mode, x, z): 4 on a hit
constexpr uint32_t kRoleKindTable = 0x0C12BF13;   // one signed byte per 4 bytes, indexed by the team's state byte

constexpr uint32_t kContextControl = 8;           // word: record whose word +120 is -2 while the claim is suspended
constexpr uint32_t kContextSides = 76;            // words: side records indexed by a player's slot (+14)

constexpr uint32_t kControlSuspended = 120;
constexpr uint32_t kPlayerId = 12;                // s8
constexpr uint32_t kPlayerFlag = 13;              // s8
constexpr uint32_t kPlayerSlot = 14;              // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerGoalX = 1148, kPlayerGoalZ = 1156;
constexpr uint32_t kTeamHeading = 640;            // s16 in B's team record
constexpr uint32_t kTeamState = 766;              // byte in B's team record
constexpr uint32_t kTeamRank = 14;                // s8 in A's team record

constexpr uint32_t kSideClaim = 872;              // word: -2 when the side has no claim
constexpr uint32_t kSideOwner = 824;              // word: the id of the player holding the ball
constexpr uint32_t kSideThreshold = 124;          // s8

}  // namespace

// ai_claim_decision @0C064E28: returns 0 (no decision), 1 or 2. `first` and `second` are player records.
int32_t claim_decision(uint32_t first, uint32_t second, ContextPointer context) {
    constexpr int32_t kNarrow = 8191, kWide = 24575;
    constexpr uint32_t kClassMask = 0xC;
    constexpr int32_t kSuspended = -2;
    constexpr int32_t kProbeHit = 4;
    constexpr uint32_t kProbeMode = 2;
    constexpr int32_t kNone = 0, kClaim = 1, kContest = 2;

    GuestFrame frame(44);  // six saved registers, the return address and four local words
    if (load<int32_t>(load<uint32_t>(context.address + kContextControl) + kControlSuspended) == kSuspended) {
        return kNone;
    }
    const auto side_of = [&](uint32_t player) {
        const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
        return load<uint32_t>(context.address + kContextSides + 4 * slot);
    };
    const uint32_t side_first = side_of(first);
    const uint32_t side_second = side_of(second);
    const uint32_t team_first = load<uint32_t>(first + Player::kTeamPointer);
    const uint32_t team_second = load<uint32_t>(second + Player::kTeamPointer);

    // Angle from the first player's goal to its position, against the second team's heading.
    const float dz = load<float>(first + kPlayerZ) - load<float>(first + kPlayerGoalZ);
    const float dx = load<float>(first + kPlayerX) - load<float>(first + kPlayerGoalX);
    const uint32_t angle_routine = load<uint32_t>(context.address);
    const uint32_t angle = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angle_routine, dx, dz)));
    const int32_t heading = load<int16_t>(team_second + kTeamHeading);
    const int32_t difference = static_cast<int16_t>(heading - static_cast<int32_t>(angle));
    const uint32_t gap = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    const bool narrow = static_cast<int32_t>(gap) < kNarrow;
    const bool wide = static_cast<int32_t>(gap) < kWide;

    const float x = load<float>(second + kPlayerX);
    const float z = load<float>(second + kPlayerZ);
    const uint32_t classes = call_game<uint32_t>(kClassifyPoint, side_second, x, z);
    const int32_t probe =
        static_cast<int32_t>(call_game<uint32_t>(kProbeCell, side_second, kProbeMode, x, z));
    const bool blocked = (classes & kClassMask) != 0;
    const uint32_t state_index = load<uint8_t>(team_second + kTeamState);
    const int32_t kind = load<int8_t>(kRoleKindTable + 4 * state_index) & 7;
    const bool holds_ball = load<uint32_t>(side_first + kSideClaim) == static_cast<uint32_t>(kSuspended) &&
                            load<uint32_t>(side_second + kSideOwner) ==
                                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(second + kPlayerId)));
    const bool owner_is_second = load<uint32_t>(side_second + kSideOwner) ==
                                 static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(second + kPlayerId)));

    // Verdict from the role kind of the second player's team state. Kinds 4, 3 and 1 prefer to contest; the others
    // to claim.
    int32_t verdict = kNone;
    if (kind == 4 || kind == 3 || kind == 1) {
        if (blocked) {
            verdict = kContest;
        } else if (holds_ball) {
            verdict = probe == kProbeHit ? kContest : kClaim;
        } else if (narrow) {
            verdict = kContest;
        } else if (wide) {
            verdict = owner_is_second ? kContest : kClaim;
        }
    } else if (blocked) {
        verdict = narrow ? kContest : (wide ? kContest : kClaim);
    } else if (holds_ball) {
        verdict = probe == kProbeHit ? kContest : kClaim;
    } else if (narrow) {
        verdict = kClaim;
    } else if (wide) {
        verdict = kClaim;
    }

    if (verdict == kNone) return kNone;
    if (load<int8_t>(first + kPlayerFlag) == 0) return kNone;
    if (load<int8_t>(side_first + kSideThreshold) < 3) return verdict;
    return load<int8_t>(team_first + kTeamRank) >= 1 ? kNone : kClaim;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C064E28, ai_claim_decision, game::player::claim_decision)
