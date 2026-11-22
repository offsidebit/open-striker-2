// AI rating of a candidate action (tentative name from the original analysis: ai_evaluate_candidate_action). The
// player looks at where the ball will be after the candidate's arrival time (a track point, or the ball itself when
// there is none), compares its distance with the other player's profile reach and its heading with the expected
// one, and rates the candidate 0 (rejected), 1 (well aligned) or 2 (acceptable). The context object is r14.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kWorldBall = 14488;        // word: the ball (x +8, z +16)
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kMatchBusy = 0;            // word
constexpr uint32_t kMatchSideA = 60;          // word; -2 means none
constexpr uint32_t kMatchActive = 80;         // word: player index, -2 means none
constexpr int32_t kNone = -2;
constexpr uint32_t kTeamCount = 784;          // word

constexpr uint32_t kPlayerHeading = 52;       // word
constexpr uint32_t kPlayerAction = 137;       // byte
constexpr uint32_t kOtherTeam = 14;           // s8
constexpr uint32_t kOtherFacing = 44;         // word
constexpr uint32_t kOtherX = 1136, kOtherZ = 1144;
constexpr uint32_t kOtherProfile = 3328;
constexpr uint32_t kProfileFacing = 132;      // s16
constexpr uint32_t kProfileReach = 148;       // float
constexpr uint32_t kProfileHeading = 680;     // s16

constexpr uint32_t kArrivalSteps = 0x0C0686AE;  // ai_steps_until_entry(player, other) -> track entry
constexpr uint32_t kTrackPoint = 0x0C071E08;    // match_track_point(world, entry, out) -> 0 when none
constexpr uint32_t kLerpFrac16 = 0x0C10A02A;    // math_lerp_frac16(angle, a, b) -> float

constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)
constexpr float kNegativeZero = -0.0f;          // (0x80000000) added to both deltas, as the original does

int32_t heading_gap(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

}  // namespace

// ai_candidate_rating @0C06465C: rating 0, 1 or 2 of the candidate for `player` against `other`.
int32_t candidate_rating(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint32_t kMinCount = 4;
    constexpr float kFarReach = 2.0f, kWideScale = 1.5f, kNormalScale = 1.0f;
    constexpr int32_t kQuarterTurn = 16383, kEighthTurn = 8191;
    const uint32_t ctx = context.address;
    GuestFrame frame(52);  // three saved registers, one float, the return address and eight local words

    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(other + kOtherTeam));
    if (load<uint8_t>(player + kPlayerAction) != 1) return 0;
    if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchActive) == kNone) return 0;
    if (!(load<uint32_t>(team + kTeamCount) >= kMinCount)) return 0;
    if (load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchBusy) != 0) return 0;

    // Locals: the other player's position (+0), the aim point (+8), their difference (+16, with -1 at +24).
    store<float>(frame[0], load<float>(other + kOtherX));
    store<float>(frame[4], load<float>(other + kOtherZ));
    uint32_t entry;
    {
        GuestFrame saved(4);  // the original keeps the out pointer on the stack across this call
        store<uint32_t>(saved[0], frame[8]);
        entry = call_game<uint32_t>(kArrivalSteps, player, other);
    }
    if (call_game<int32_t>(kTrackPoint, load<uint32_t>(ctx + kContextWorld), entry + 6, frame[8]) == 0) {
        store<float>(frame[8], load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallX));
        store<float>(frame[12],
                     load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallZ));
    }
    store<float>(frame[16], load<float>(frame[8]) - load<float>(frame[0]));
    store<float>(frame[20], load<float>(frame[12]) - load<float>(frame[4]));
    store<float>(frame[24], -1.0f);
    const uint32_t profile = load<uint32_t>(other + kOtherProfile);

    uint32_t heading;
    if (0.0f > load<float>(frame[24])) {
        const uint32_t routine = load<uint32_t>(ctx);
        const float dz = load<float>(frame[20]) + kNegativeZero;
        const float dx = load<float>(frame[16]) + kNegativeZero;
        heading = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(routine, dx, dz)));
    } else {
        heading = load<uint32_t>(frame[28]);  // never written here: whatever the stack held
    }

    float distance;
    if (0.0f > load<float>(frame[24])) {
        const float dz = load<float>(frame[20]);
        const float dzSquare = dz * dz;
        const float dx = load<float>(frame[16]);
        if (kTinySquare > dx * dx + dzSquare) {
            distance = 0.0f;
        } else {
            const float dz2 = load<float>(frame[20]);
            const float dzSquare2 = dz2 * dz2;
            const float dx2 = load<float>(frame[16]);
            distance = std::sqrt(dx2 * dx2 + dzSquare2);
        }
    } else {
        distance = load<float>(frame[24]);
    }

    // Within the profile's reach, the heading tolerance is wider.
    const uint32_t match = load<uint32_t>(ctx + kContextMatch);
    const bool withinReach = 0.0f > distance - load<float>(profile + kProfileReach);
    const uint32_t activePlayer = load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(match + kMatchActive));
    const uint32_t activeProfile = load<uint32_t>(activePlayer + kOtherProfile);
    const int32_t turn = static_cast<int16_t>(heading - load<uint32_t>(player + kPlayerHeading));
    float scale;
    if (load<int32_t>(match + kMatchSideA) == kNone && load<float>(activeProfile + kProfileReach) > kFarReach) {
        scale = kWideScale;
    } else {
        if (heading_gap(load<int16_t>(activeProfile + kProfileHeading), load<uint32_t>(player + kPlayerHeading)) <
            kQuarterTurn) {
            return 0;
        }
        scale = withinReach ? kWideScale : kNormalScale;
    }
    if (distance > call_game<float>(kLerpFrac16, turn, scale, 0.0f)) return 0;

    const int32_t facing = heading_gap(load<int16_t>(profile + kProfileFacing), load<uint32_t>(other + kOtherFacing));
    if (!(facing >= kEighthTurn)) return 1;
    if (facing >= kQuarterTurn) return 0;
    return 2;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06465C, ai_candidate_rating, game::player::candidate_rating)
