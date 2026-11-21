// Choice of an action code from the angle between a player's movement and the other player's team heading.
// `player` (r4) and `other` (r5) are player records (team record +0xD00, position +1136/+1144 and a second point
// +1148/+1156, id +68, float +1184); the context (r14) is the match context.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClaimDecision = 0x0C064E28;     // ai_claim_decision(player, other) -> byte
constexpr uint32_t kSideClass = 0x0C0655A4;         // player_side_class(player, other) -> code
constexpr uint32_t kCollisionRadii = 0x0C06553A;    // player_get_collision_radii(player, out a, out b)
constexpr uint32_t kModeAllowedBits = 0x0C113202;   // player_mode_allowed_bits(bits)

// Player record.
constexpr uint32_t kPlayerId = 68;                  // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;          // floats: position
constexpr uint32_t kPlayerFromX = 1148, kPlayerFromZ = 1156;  // floats: the point the direction is taken from
constexpr uint32_t kPlayerReach = 1184;             // float: compared with the mean collision radius

// Team record.
constexpr uint32_t kTeamSideFlag = 119;             // s8: the two teams' flags are and-ed
constexpr uint32_t kTeamHeading = 640;              // s16: heading
constexpr uint32_t kTeamTypeIndex = 766;            // byte: index into the player type table

// Match context and its records.
constexpr uint32_t kCtxDecision = 8;                // word: record holding the claimed slot and the decision byte
constexpr uint32_t kCtxMatch = 52;                  // word: match record (mode s16 +8, counter word +44)
constexpr uint32_t kDecisionSlot = 120;             // s8: -2 = no slot claimed
constexpr uint32_t kDecisionByte = 136;             // byte: the claim decision
constexpr uint32_t kMatchMode = 8;                  // s16
constexpr uint32_t kMatchCounter = 44;              // word: its parity and its value mod 5 vary the choice
constexpr int32_t kNoSlot = -2;
constexpr int32_t kModeA = 1, kModeB = 12;          // modes that always refresh the decision
constexpr uint32_t kModeOptionBit = 4;

// Player type table: one 4-byte entry per type index; the low 3 bits of its first byte are the type's class.
constexpr uint32_t kPlayerTypes = 0x0C12BF13;
constexpr uint32_t kClassMask = 0x7;

// Angle bands (1/65536 turn).
constexpr int32_t kTwelfthTurn = 2730;
constexpr int32_t kSixthTurn = 10922;
constexpr int32_t kThirdTurn = 21845;
constexpr int32_t kFiveTwelfthsTurn = 27306;

constexpr int32_t kNoCode = -1;
constexpr int32_t kRemappedCode = 85, kRemappedTo = 125;  // a side class of 85 (as a byte) becomes 125
constexpr int32_t kSpecialId = 510;

uint16_t angle_magnitude(int32_t difference) {
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

}  // namespace

// Returns an action code for `player` from the angle between his direction of movement (from +1148/+1156 to his
// position) and the heading of `other`'s team, by the class of `other`'s team type; -1 for class 0, 6 and 7. On the
// way it refreshes the claim decision byte (+136 of the context's +8 record) unless no slot is claimed.
int32_t pick_action_code_by_angle(uint32_t player, uint32_t other, ContextPointer context) {
    // r8..r13, fr15, pr and 16 bytes of locals: the two collision radii at +0 and +4.
    GuestFrame frame(48);
    const uint32_t ctx = context.address;
    const uint32_t playerTeam = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t otherTeam = load<uint32_t>(other + Player::kTeamPointer);

    const uint32_t angleRoutine = load<uint32_t>(ctx);
    const float dx = load<float>(player + kPlayerX) - load<float>(player + kPlayerFromX);
    const float dz = load<float>(player + kPlayerZ) - load<float>(player + kPlayerFromZ);
    const uint16_t direction = static_cast<uint16_t>(call_game<int32_t>(angleRoutine, dx, dz));
    const int32_t angle = angle_magnitude(static_cast<int16_t>(load<int16_t>(otherTeam + kTeamHeading) - direction));

    const int32_t claimedSlot = load<int8_t>(load<uint32_t>(ctx + kCtxDecision) + kDecisionSlot);
    const int32_t bothFlags = load<int8_t>(otherTeam + kTeamSideFlag) & load<int8_t>(playerTeam + kTeamSideFlag);
    const bool unclaimedPair = claimedSlot == kNoSlot && bothFlags == 1;

    const auto match_mode = [&] { return load<int16_t>(load<uint32_t>(ctx + kCtxMatch) + kMatchMode); };
    const int32_t mode = match_mode();
    bool refresh = mode == kModeA || mode == kModeB;
    if (!refresh) {
        refresh = call_game<uint32_t>(kModeAllowedBits, kModeOptionBit) != 0 && match_mode() != 0;
    }
    if (claimedSlot != kNoSlot) {
        const uint32_t decision = load<uint32_t>(ctx + kCtxDecision) + kDecisionByte;
        if (refresh) {
            // The byte's address stays pushed across the call.
            const PushedWords saved{decision};
            store<uint8_t>(decision, call_game<uint8_t>(kClaimDecision, player, other));
        } else {
            store<uint8_t>(decision, 0);
        }
    }

    const auto decided = [&] { return load<int8_t>(load<uint32_t>(ctx + kCtxDecision) + kDecisionByte) != 0; };
    const auto counter = [&] { return load<int32_t>(load<uint32_t>(ctx + kCtxMatch) + kMatchCounter); };
    const auto counter_even = [&] { return counter() % 2 == 0; };
    const auto counter_mod5_zero = [&] { return game_mod(counter(), 5) == 0; };
    const auto side_class = [&] { return call_game<int32_t>(kSideClass, player, other); };

    const uint32_t typeIndex = load<uint8_t>(otherTeam + kTeamTypeIndex);
    switch (load<int8_t>(kPlayerTypes + 4 * typeIndex) & kClassMask) {
        case 1: {
            int32_t code;
            if (unclaimedPair) {
                code = side_class();
            } else if (angle > kFiveTwelfthsTurn) {
                code = 51;
            } else if (angle > kSixthTurn) {
                code = 92;
            } else if (decided() && counter_even()) {
                code = 50;
            } else {
                code = counter_mod5_zero() ? 50 : 49;
            }
            return static_cast<int8_t>(code) == kRemappedCode ? kRemappedTo : code;
        }
        case 2:
            if (unclaimedPair) return side_class();
            if (angle > kFiveTwelfthsTurn) return 82;
            if (!(angle > kSixthTurn)) return 49;
            if (counter_even() && decided()) return 101;
            if (!(angle > kSixthTurn)) return 49;
            return counter_mod5_zero() ? 101 : 49;
        case 3:
            if (load<int16_t>(player + kPlayerId) == kSpecialId) return 83;
            return angle > kThirdTurn ? 51 : 50;
        case 4:
            return claimedSlot == kNoSlot ? side_class() : 49;
        case 5: {
            if (!(angle >= kTwelfthTurn)) return 93;
            if (angle > kFiveTwelfthsTurn) return 81;
            if (angle > kSixthTurn && counter_even() && decided()) return 101;
            // Compare the player's reach with the mean of his two collision radii.
            const float reach = load<float>(player + kPlayerReach);
            call_game<void>(kCollisionRadii, player, frame[0], frame[4]);
            const float meanRadius = (load<float>(frame[0]) + load<float>(frame[4])) / 2.0f;
            return reach > meanRadius ? 95 : 94;
        }
        default:
            return kNoCode;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C064B90, ai_pick_action_code_by_angle, game::player::pick_action_code_by_angle)
