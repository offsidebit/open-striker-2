// Cost estimates of the follow steps (ai_step_follow_ball and its relatives in chase.cpp). A step record holds the
// followed object (+0), its own player (+4) and a sub-state byte (+14). The cost of reaching a point is kept as a
// pair: a whole count (int) and an allowance (float), both accumulated through pointers. Fixed parts are added by
// follow_base_cost, per-entry parts by follow_entry_cost; follow_candidate turns them into an index into the match's
// event track and follow_point_within_budget compares them with a distance. The game's meaning of the two
// quantities has not been established beyond that; constants are named by where they are added.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Step record.
constexpr uint32_t kStepFollowed = 0;      // word: the followed object
constexpr uint32_t kStepSubState = 14;     // byte: 2 makes the late-action surcharge larger
constexpr uint32_t kStepTrackIndex = 144;  // word: chosen track entry
constexpr uint32_t kStepTargetX = 160;     // three floats: the chosen entry's x, y, z
constexpr uint32_t kStepTargetY = 164;
constexpr uint32_t kStepTargetZ = 168;
constexpr uint8_t kSubStateLate = 2;

// Followed object.
constexpr uint32_t kObjectX = 1136;  // float
constexpr uint32_t kObjectZ = 1144;  // float

// Match context and world record.
constexpr uint32_t kContextWorld = 4;   // context word: world record
constexpr uint32_t kWorldTrackBase = 4; // world word: index of the current track entry
constexpr uint32_t kWorldTrackLast = 8; // world word: last usable track index

// Game functions.
constexpr uint32_t kActionCodeLate = 0x0C09CB84;  // player_target_action_code_ge_71(step)
constexpr uint32_t kBaseCost = 0x0C0A2A20;        // follow_base_cost below
constexpr uint32_t kEntryCost = 0x0C0A2972;       // follow_entry_cost below
constexpr uint32_t kTrackEntryFor =
    0x0C0A2AD8;   // ai_follow_track_index_for_allowance(step, fr4 = allowance): a track index, 0 for none
constexpr uint32_t kEventXyz = 0x0C070F50;        // match_event_get_xyz(world, index, &x, &y, &z on the stack)

// Base cost parts: (allowance, count) pairs.
constexpr float kBaseAllowance = 0x1.A17C1Ap+0f;  // game value 1.63079989
constexpr uint32_t kBaseCount = 17;
constexpr uint32_t kLateCount = 15, kLateCountSubState2 = 21;
constexpr float kKindOneFlagAllowance = 0x1.735A84p+0f;  // game value 1.45059991 (also the far surcharge)
constexpr uint32_t kKindOneFlagCount = 19;
constexpr float kKindOneAllowance = 0x1.CCCCCCp-1f;  // game value 0.899999976
constexpr uint32_t kKindOneCount = 15;
constexpr float kOtherKindAllowance = 1.5f;
constexpr uint32_t kOtherKindCount = 13;

// Per-entry cost parts.
constexpr float kFirstEntryAllowance = 0x1.FB7E90p+0f;  // game value 1.98239994
constexpr float kNextEntryAllowance = 0x1.0AC082p+1f;   // game value 2.08399987
constexpr uint32_t kFirstEntryCount = 15, kNextEntryCount = 17;
constexpr float kPlainEntryAllowance = 0x1.999998p-1f;  // game value 0.799999952
constexpr uint32_t kPlainEntryCount = 20;

constexpr float kZeroDistance = 0x1.AD7F28p-24f;  // game value 9.99999941e-08: below it (squared) the distance is 0
constexpr float kNearDistance = 0x1.8A6B4Ep+1f;   // game value 3.08139968

void add_allowance(uint32_t allowance, float amount) { store<float>(allowance, load<float>(allowance) + amount); }
// Counts wrap at 32 bits like the original's adds.
void add_count(uint32_t count, uint32_t amount) { store<uint32_t>(count, load<uint32_t>(count) + amount); }

}  // namespace

// ai_follow_base_cost: the fixed part of a follow cost. With `flag` set: a surcharge when the step's action code is late
// (21 with sub-state 2, else 15 - nothing when the code is earlier), then 1.6308 / 17. Kind 1 adds 1.4506 / 19 when
// `flag` is set and then 0.9 / 15; any other kind adds 1.5 / 13. The allowance pointer is the fifth argument.
void follow_base_cost(uint32_t step, uint32_t flag, uint32_t kind, uint32_t count) {
    constexpr uint32_t kKindOne = 1;
    constexpr uint32_t kStep = 0, kFlag = 4, kKind = 8;
    const uint32_t allowance = stack_argument(0);
    GuestFrame frame(24);  // two saved registers, the return address and the step, flag and kind locals
    store<uint32_t>(frame[kStep], step);
    store<uint32_t>(frame[kFlag], flag);
    store<uint32_t>(frame[kKind], kind);
    if (flag != 0) {
        if (call_game<int32_t>(kActionCodeLate, step) != 0) {
            add_count(count, load<uint8_t>(step + kStepSubState) == kSubStateLate ? kLateCountSubState2 : kLateCount);
        }
        add_allowance(allowance, kBaseAllowance);
        add_count(count, kBaseCount);
    }
    if (kind == kKindOne) {
        if (flag != 0) {
            add_allowance(allowance, kKindOneFlagAllowance);
            add_count(count, kKindOneFlagCount);
        }
        add_allowance(allowance, kKindOneAllowance);
        add_count(count, kKindOneCount);
    } else {
        add_allowance(allowance, kOtherKindAllowance);
        add_count(count, kOtherKindCount);
    }
}

// ai_follow_entry_cost: the cost of following `entries` track entries ahead. The base cost is flagged when `kind` is 0 or
// `mode` is 1. Flagged, a non-zero count of entries adds 1.9824 + 2.084 per further entry to the allowance and
// 15 + 17 per further entry to the count; unflagged, every entry adds 0.8 and 20. Finally kind 0 adds 1.5 / 13 and
// any other kind 0.9 / 15. The count and allowance pointers are the fifth and sixth arguments.
void follow_entry_cost(uint32_t step, int32_t entries, uint32_t kind, uint32_t mode) {
    const uint32_t count = stack_argument(0);
    const uint32_t allowance = stack_argument(1);
    GuestFrame frame(24);  // five saved registers and the return address
    const uint32_t flag = (kind == 0 || mode == 1) ? 1 : 0;
    {
        const PushedWords pushed{allowance};
        call_game<void>(kBaseCost, step, flag, kind, count);
    }
    if (flag == 0) {
        store<float>(allowance, kPlainEntryAllowance * static_cast<float>(entries) + load<float>(allowance));
        add_count(count, kPlainEntryCount * static_cast<uint32_t>(entries));
    } else if (entries != 0) {
        const uint32_t further = static_cast<uint32_t>(entries) - 1;
        const float furtherCount = static_cast<float>(static_cast<int32_t>(further));
        const float extra = kNextEntryAllowance * furtherCount + kFirstEntryAllowance;
        add_allowance(allowance, extra);
        add_count(count, kNextEntryCount * further + kFirstEntryCount);
    }
    if (kind == 0) {
        add_allowance(allowance, kOtherKindAllowance);
        add_count(count, kOtherKindCount);
    } else {
        add_allowance(allowance, kKindOneAllowance);
        add_count(count, kKindOneCount);
    }
}

// ai_follow_candidate: a candidate track index for following `entries` entries ahead: the entry cost's count is added to
// the world's current track index (0 when that passes the last usable index), and ai_follow_track_index_for_allowance maps the allowance
// to a track index. Returns that index when it lies beyond the counted one, 0 when the counted index is 0 and -1
// when ai_follow_track_index_for_allowance finds nothing or the index is not beyond.
int32_t follow_candidate(uint32_t step, int32_t entries, uint32_t kind, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kAllowance = 0, kCount = 4, kStep = 8;
    constexpr int32_t kNone = -1;
    GuestFrame frame(20);  // saved register, return address and the allowance, count and step locals
    store<float>(frame[kAllowance], 0.0f);
    store<uint32_t>(frame[kCount], 0);
    store<uint32_t>(frame[kStep], step);
    {
        const PushedWords pushed{frame[kAllowance], frame[kCount]};
        call_game<void>(kEntryCost, load<uint32_t>(frame[kStep]), entries, kind, mode);
    }
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    int32_t index = static_cast<int32_t>(load<uint32_t>(frame[kCount]) + load<uint32_t>(world + kWorldTrackBase));
    if (index > load<int32_t>(world + kWorldTrackLast)) index = 0;
    const float allowance = load<float>(frame[kAllowance]);
    const int32_t found = call_game<int32_t>(kTrackEntryFor, load<uint32_t>(frame[kStep]), allowance);
    if (found == 0) return kNone;
    if (index == 0) return 0;
    return found > index ? found : kNone;
}

// ai_follow_point_within_budget: whether the followed object can reach (x, z) within `budget`. The object is far when `flag` is 0 or
// its distance exceeds 3.0814; the base cost (kind = `flag`) is taken from the budget, a far object paying another
// 1.4506 / 19. Returns 0 when the budget is exhausted or the distance left after the allowance exceeds what the
// remaining budget covers (0.8 per 20 for a near object; 2.084 per 17 beyond 15, after another 1.9824, for a far
// one), otherwise 1.
int32_t follow_point_within_budget(uint32_t step, uint32_t flag, int32_t budget, float x, float z) {
    constexpr uint32_t kAllowance = 0, kCount = 4, kFlag = 8, kBudget = 12;
    constexpr int32_t kFarFreeCount = 15;
    constexpr float kFarCountDivisor = 17.0f, kNearCountDivisor = 20.0f;
    GuestFrame frame(32);  // saved register, two saved floats, return address and four locals
    store<uint32_t>(frame[kFlag], flag);
    store<int32_t>(frame[kBudget], budget);
    const uint32_t followed = load<uint32_t>(step + kStepFollowed);
    const float dx = load<float>(followed + kObjectX) - x;
    const float dz = load<float>(followed + kObjectZ) - z;
    const float squared = dx * dx + dz * dz;
    const float distance = kZeroDistance > squared ? 0.0f : std::sqrt(squared);
    const bool far = load<uint32_t>(frame[kFlag]) == 0 || distance > kNearDistance;
    store<uint32_t>(frame[kCount], 0);
    store<float>(frame[kAllowance], 0.0f);
    {
        const PushedWords pushed{frame[kAllowance]};
        call_game<void>(kBaseCost, step, far ? 1u : 0u, load<uint32_t>(frame[kFlag]), frame[kCount]);
    }
    uint32_t left = load<uint32_t>(frame[kBudget]) - load<uint32_t>(frame[kCount]);
    if (far) {
        add_allowance(frame[kAllowance], kKindOneFlagAllowance);
        left -= kKindOneFlagCount;
    }
    const int32_t remaining = static_cast<int32_t>(left);
    if (remaining < 0) return 0;
    float slack = distance - load<float>(frame[kAllowance]);
    float covered;
    if (!far) {
        covered = static_cast<float>(remaining) / kNearCountDivisor * kPlainEntryAllowance;
    } else {
        covered = 0.0f;
        if (remaining > kFarFreeCount) {
            slack = slack - kFirstEntryAllowance;
            covered = static_cast<float>(remaining - kFarFreeCount) / kFarCountDivisor;
        }
        covered = covered * kNextEntryAllowance;
    }
    return slack > covered ? 0 : 1;
}

// ai_follow_refresh_target: copies the position of the step's track entry (+144) into the step's target (+160..+168). An index
// of 0 or one past the world's last usable index is replaced by that last index (and +144 is cleared).
void follow_refresh_target(uint32_t step, ContextPointer context) {
    GuestFrame frame(8);  // saved register and the return address
    const int32_t chosen = load<int32_t>(step + kStepTrackIndex);
    int32_t index = chosen;
    if (chosen == 0 || chosen > load<int32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldTrackLast)) {
        index = load<int32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldTrackLast);
        store<uint32_t>(step + kStepTrackIndex, 0);
    }
    const PushedWords pushed{step + kStepTargetZ};
    call_game<void>(kEventXyz, load<uint32_t>(context.address + kContextWorld), index, step + kStepTargetX,
                    step + kStepTargetY);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A2A20, ai_follow_base_cost, game::player::follow_base_cost)
VS2_GAME_FUNCTION(0x0C0A2972, ai_follow_entry_cost, game::player::follow_entry_cost)
VS2_GAME_FUNCTION(0x0C0A2618, ai_follow_candidate, game::player::follow_candidate)
VS2_GAME_FUNCTION(0x0C0A2888, ai_follow_point_within_budget, game::player::follow_point_within_budget)
VS2_GAME_FUNCTION(0x0C0A2E9A, ai_follow_refresh_target, game::player::follow_refresh_target)
