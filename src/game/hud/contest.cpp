// A random contest between two entries of the strength table at 0C17B228
// (one float per entry), played as a best-of series with rand_float_abs.
// What the entries stand for has not been established; the record handed in
// (`owner`, the same record whose codes the HUD's glyph rows show) selects
// the rules with its byte +161 and records one particular result in +164.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"

namespace vs2::game::hud {

// match_resolve_contest: plays entry `a` against entry `b` and returns 0 when `a`
// wins, 1 when `b` does. The weaker entry's share is its strength, adjusted
// by the rules, over the sum with the stronger one's; each round it wins
// when that share exceeds a random value.
//  * Owner byte +161 = 1: three rounds; when the match record's current slot
//    is one of the two entries the weaker plays at the stronger's strength;
//    otherwise it is handicapped when the stronger entry is listed in the
//    two codes at 0C19A2F4 (by 0.1 or 0.05, first or second) or gets 0.1
//    more when the strength gap exceeds 0.1.
//  * Otherwise by the match record's byte +11: mode 1 - five rounds with the
//    same handicap or 0.05 more past a gap of 0.05; mode 2 - five rounds at
//    0.9 of its strength; any other - seven rounds at 0.8.
// Outside +161 = 1, a win of entry 18 over entry 12 sets the owner's +164.
int32_t play_contest(ContextPointer context, uint32_t owner, uint32_t a, uint32_t b) {
    constexpr uint32_t kStrengths = 0x0C17B228;        // float per entry
    constexpr uint32_t kListed = 0x0C19A2F4;           // s8[2]: entry codes
    constexpr uint32_t kListedCount = 2;
    constexpr uint32_t kRandFloat = 0x0C10AA1C;        // rand_float_abs(): uses the context
    constexpr uint32_t kRules = 161;                   // u8 of the owner
    constexpr uint32_t kUpsetFlag = 164;               // word of the owner
    constexpr uint32_t kUpsetWinner = 18, kUpsetLoser = 12;
    constexpr float kHandicapStep = 0x1.999998p-5f;    // 0.05 (0x3D4CCCCC)
    constexpr float kBonusFirst = 0x1.999998p-4f;      // 0.1 (0x3DCCCCCC)
    constexpr float kModeTwoShare = 0.9f;              // 0x3F666666
    constexpr float kOtherShare = 0x1.999998p-1f;      // 0.8 (0x3F4CCCCC)
    constexpr int32_t kFirstRules = 1, kModeOne = 1, kModeTwo = 2;
    constexpr int32_t kRoundsFirst = 3, kRoundsMode = 5, kRoundsOther = 7;

    // Six saved registers, fr15, pr and 20 bytes of locals.
    GuestFrame frame(52);
    const uint32_t currentSlot =
        static_cast<uint32_t>(static_cast<int32_t>(match::MatchRecord(context).current_slot()));
    const auto strength = [](uint32_t entry) { return load<float>(kStrengths + 4 * entry); };

    // The stronger of the two (b on a tie or NaN) and the result for each.
    const bool aStronger = strength(a) > strength(b);
    const int32_t strongerResult = aStronger ? 0 : 1, weakerResult = aStronger ? 1 : 0;
    const uint32_t stronger = aStronger ? a : b, weaker = aStronger ? b : a;
    const float strong = strength(stronger);
    float weak = strength(weaker);
    const float gap = strong - weak;

    bool listed = false;
    float handicap = 0.0f;
    int32_t step = static_cast<int32_t>(kListedCount);
    for (uint32_t code = kListed; code < kListed + kListedCount; ++code, --step) {
        if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(code))) == stronger) {
            listed = true;
            handicap = 1.0f - static_cast<float>(step) * kHandicapStep;
            break;
        }
    }

    int32_t rounds;
    if (load<uint8_t>(owner + kRules) == kFirstRules) {
        rounds = kRoundsFirst;
        if (currentSlot == stronger || currentSlot == weaker) {
            weak = strong;
        } else if (listed) {
            weak = weak * handicap;
        } else if (gap > kBonusFirst) {
            weak = weak + kBonusFirst;
        }
    } else {
        const uint8_t mode = load<uint8_t>(match::MatchRecord(context).address() + 11);
        if (mode == kModeOne) {
            rounds = kRoundsMode;
            if (listed) {
                weak = weak * handicap;
            } else if (gap > kHandicapStep) {
                weak = weak + kHandicapStep;
            }
        } else if (mode == kModeTwo) {
            rounds = kRoundsMode;
            weak = weak * kModeTwoShare;
        } else {
            rounds = kRoundsOther;
            weak = weak * kOtherShare;
        }
    }

    const float share = weak / (weak + strong);
    int8_t weakerWins = 0, strongerWins = 0;
    for (int32_t round = 1; round <= rounds; ++round) {
        if (share > call_game<float>(kRandFloat, context)) {
            ++weakerWins;
        } else {
            ++strongerWins;
        }
    }

    const bool weakerWon = weakerWins > strongerWins;
    const uint32_t winner = weakerWon ? weaker : stronger, loser = weakerWon ? stronger : weaker;
    if (load<uint8_t>(owner + kRules) != kFirstRules && loser == kUpsetLoser && winner == kUpsetWinner) {
        store<uint32_t>(owner + kUpsetFlag, 1);
    }
    return weakerWon ? weakerResult : strongerResult;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10952E, match_resolve_contest, game::hud::play_contest)
