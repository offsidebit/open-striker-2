// The group stage of the competition screen: the entries (32, or 37 when the match state's mode +8 is non-zero) are
// shuffled into eight groups of four, every group plays a round robin through match_resolve_contest, and its two
// best (by wins, ties settled by another contest) take their seats in the sixteen-entry bracket (seat table
// 0C19A2F6). The player's own entry (the code of its side's slot) is forced into the top two of its group; when its
// seat lies in the half of the other side, the bracket's halves are swapped.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kRandFloat = 0x0C10AA1C;         // rand_float_abs() -> [0, 1]
constexpr uint32_t kResolveContest = 0x0C10952E;    // match_resolve_contest(competition, a, b) -> 0 when a wins

constexpr uint32_t kSeats = 0x0C19A2F6;             // s8[8][2]: the bracket seats of each group's first and second

// Competition record.
constexpr uint32_t kOwnPair = 0, kOwnPlace = 4;     // u32: where the own entry sits in the bracket
constexpr uint32_t kQualified = 8;                  // u32 per entry code: 1 when it reached the bracket
constexpr uint32_t kBracket = 168;                  // s8[16]: entry codes by seat

// Match controller, match record and match state.
constexpr uint32_t kMatchRecord = 12, kMatchState = 52;
constexpr uint32_t kRecordSide = 10;                // s8: the player's side
constexpr uint32_t kSlots = 36, kSlotSize = 36, kSlotCode = 8;
constexpr uint32_t kStateMode8 = 8;

// The original's frame keeps its arrays as bytes at these offsets. They stay there (in game memory): the shuffle
// can index one past the shuffled range when rand_float_abs returns 1, and the swap flag is not always written, so
// both read whatever the frame held before.
constexpr uint32_t kFrameOwnCode = 24, kFrameOwnSide = 36, kFrameOwnGroup = 56, kFrameSwapHalves = 60;
constexpr uint32_t kFrameBracket = 64;      // s8[16]
constexpr uint32_t kFrameSortedWins = 80;   // s8[4]: wins of the group's standings
constexpr uint32_t kFrameWins = 84;         // s8[4]: wins of the group's members, in group order
constexpr uint32_t kFrameStandings = 88;    // s8[4]: entry codes, best first (-2: empty)
constexpr uint32_t kFrameGroups = 92;       // s8[32]: eight groups of four entry codes
constexpr uint32_t kFrameOrder = 124;       // s8[37]: the shuffled entry codes

constexpr int32_t kGroupCount = 8, kGroupSize = 4, kHalfSeats = 8;
constexpr int8_t kEmpty = -2;
constexpr int32_t kNoEntry = 37;            // an own code outside the entries

}  // namespace

// competition_setup_entry_order @0C1087CC: the frame is the original's (six registers, fr12, pr, 164 bytes) and its
// byte arrays are used in place. Contest results are compared as signed bytes, as the original does.
void competition_setup_entry_order(uint32_t competition, ContextPointer context) {
    GuestFrame frame(196);
    const auto get = [&frame](uint32_t offset, int32_t index = 0) {
        return static_cast<int32_t>(load<int8_t>(frame[offset + static_cast<uint32_t>(index)]));
    };
    const auto put = [&frame](uint32_t offset, int32_t index, int32_t value) {
        store<int8_t>(frame[offset + static_cast<uint32_t>(index)], static_cast<int8_t>(value));
    };
    const auto contest = [competition](int32_t a, int32_t b) {
        return static_cast<int8_t>(call_game<int32_t>(kResolveContest, competition, a, b));
    };

    put(kFrameOwnGroup, 0, kEmpty);
    const uint32_t matchRecord = load<uint32_t>(context.address + kMatchRecord);
    put(kFrameOwnSide, 0, load<int8_t>(matchRecord + kRecordSide));
    const uint32_t ownSlot = matchRecord + kSlots + kSlotSize * static_cast<uint32_t>(get(kFrameOwnSide));
    put(kFrameOwnCode, 0, load<int8_t>(ownSlot + kSlotCode));
    const int32_t count = load<int16_t>(load<uint32_t>(context.address + kMatchState) + kStateMode8) == 0 ? 32 : 37;

    for (int32_t code = 0; code < count; ++code) {
        put(kFrameOrder, code, code);
        store<uint32_t>(competition + kQualified + 4 * static_cast<uint32_t>(code), 0);
    }
    // Shuffle: each position swaps with a random one at or before it (or one past it when the draw is exactly 1).
    for (int32_t position = 1; position < count; ++position) {
        const float range = static_cast<float>(position + 1);
        const float draw = call_game<float>(kRandFloat);
        const int32_t current = get(kFrameOrder, position);
        const int32_t other = static_cast<int32_t>(op_ftrc(range * draw));
        put(kFrameOrder, position, get(kFrameOrder, other));
        put(kFrameOrder, other, current);
    }

    const int32_t ownCode = get(kFrameOwnCode);
    for (int32_t group = 0; group < kGroupCount; ++group) {
        for (int32_t member = 0; member < kGroupSize; ++member) {
            const int32_t code = get(kFrameOrder, kGroupSize * group + member);
            put(kFrameGroups, kGroupSize * group + member, code);
            if (code == ownCode) put(kFrameOwnGroup, 0, group);
        }
    }
    if (ownCode == kNoEntry) {
        constexpr float kGroups = 8.0f;
        const float draw = call_game<float>(kRandFloat);
        put(kFrameOwnGroup, 0, static_cast<int32_t>(op_ftrc(draw * kGroups)));
    }

    for (int32_t group = 0; group < kGroupCount; ++group) {
        const int32_t first = kGroupSize * group;
        for (int32_t i = 0; i < kGroupSize; ++i) {
            put(kFrameWins, i, 0);
            put(kFrameSortedWins, i, 0);
            put(kFrameStandings, i, kEmpty);
        }
        // Round robin.
        for (int32_t a = 0; a < kGroupSize - 1; ++a) {
            for (int32_t b = a + 1; b < kGroupSize; ++b) {
                const int32_t winner = contest(get(kFrameGroups, first + a), get(kFrameGroups, first + b)) == 0 ? a : b;
                put(kFrameWins, winner, get(kFrameWins, winner) + 1);
            }
        }
        // Standings: each member goes in front of the first place it beats (more wins, or the same and a won
        // contest). The shift that makes room starts at index 3 - place, as the original's does.
        for (int32_t member = 0; member < kGroupSize; ++member) {
            for (int32_t place = 0; place < kGroupSize; ++place) {
                const int32_t placed = get(kFrameStandings, place);
                bool goesHere = placed == kEmpty;
                if (!goesHere) {
                    if (!(get(kFrameSortedWins, place) >= get(kFrameWins, member))) {
                        goesHere = true;
                    } else if (get(kFrameSortedWins, place) == get(kFrameWins, member)) {
                        goesHere = contest(placed, get(kFrameGroups, first + member)) == 1;
                    }
                }
                if (!goesHere) continue;
                for (int32_t k = kGroupSize - 1 - place; k > place; --k) {
                    put(kFrameSortedWins, k, get(kFrameSortedWins, k - 1));
                    put(kFrameStandings, k, get(kFrameStandings, k - 1));
                }
                put(kFrameSortedWins, place, get(kFrameWins, member));
                put(kFrameStandings, place, get(kFrameGroups, first + member));
                break;
            }
        }
        // The own entry takes one of the two qualifying places of its group: it plays the leader, and the winner of
        // the leader against the runner-up keeps the other place.
        if (get(kFrameOwnGroup) == group) {
            const bool force = ownCode == kNoEntry ||
                               (get(kFrameStandings, 0) != ownCode && get(kFrameStandings, 1) != ownCode);
            if (force) {
                const int32_t winnerIndex = contest(get(kFrameStandings, 0), get(kFrameStandings, 1));
                const int32_t leader = get(kFrameStandings, 0);
                const int32_t survivor = get(kFrameStandings, winnerIndex);
                if (contest(ownCode, leader) == 0) {
                    put(kFrameStandings, 0, get(kFrameOwnCode));
                    put(kFrameStandings, 1, survivor);
                } else {
                    put(kFrameStandings, 0, survivor);
                    put(kFrameStandings, 1, get(kFrameOwnCode));
                }
            }
        }
        // Seats of the two qualifiers; the own entry's seat decides whether the halves are swapped.
        for (int32_t place = 0; place < 2; ++place) {
            const int32_t seat = load<int8_t>(kSeats + 2 * static_cast<uint32_t>(group) + static_cast<uint32_t>(place));
            put(kFrameBracket, seat, get(kFrameStandings, place));
            if (get(kFrameStandings, place) != ownCode) continue;
            const int32_t side = get(kFrameOwnSide);
            const bool ownHalf = (side == 0 && !(seat > kHalfSeats - 1)) || (side == 1 && seat >= kHalfSeats);
            put(kFrameSwapHalves, 0, ownHalf ? 0 : 1);
        }
    }

    if (get(kFrameSwapHalves) == 1) {
        for (int32_t seat = 0; seat < kHalfSeats; ++seat) {
            const int32_t mirrored = get(kFrameBracket, seat + kHalfSeats);
            const int32_t current = get(kFrameBracket, seat);
            put(kFrameBracket, seat, mirrored);
            put(kFrameBracket, seat + kHalfSeats, current);
        }
    }
    for (int32_t pair = 0; pair < kHalfSeats; ++pair) {
        for (int32_t place = 0; place < 2; ++place) {
            const int32_t code = get(kFrameBracket, 2 * pair + place);
            store<int8_t>(competition + kBracket + 2 * static_cast<uint32_t>(pair) + static_cast<uint32_t>(place),
                          static_cast<int8_t>(code));
            store<uint32_t>(competition + kQualified + 4 * static_cast<uint32_t>(code), 1);
            if (code == ownCode) {
                store<uint32_t>(competition + kOwnPair, static_cast<uint32_t>(pair));
                store<uint32_t>(competition + kOwnPlace, static_cast<uint32_t>(place));
            }
        }
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C1087CC, competition_setup_entry_order, game::hud::competition_setup_entry_order)
