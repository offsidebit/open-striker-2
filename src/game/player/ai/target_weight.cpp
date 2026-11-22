// Weighting of a candidate target for the AI's action choice: how attractive it is to act on `target` given the
// angular distances involved. The caller's "current object" (r14) is a ContextPointer whose fields are named by
// offset because what that record is has not been established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomFunction = refs::kRandomAbs;    // rand_float_abs()
constexpr uint32_t kMotionFlagCheck = 0x0C07EB04;        // player_check_motion_flag(record): non-zero when blocked
constexpr uint32_t kRoleWeightTable = 0x0C12C24C;        // one byte per role value

constexpr uint32_t kContextCandidates = 100;  // four words: candidate records
constexpr uint32_t kContextControl = 8;       // word: record whose word +60 is a candidate's id
constexpr uint32_t kContextFlags = 4;         // word: record whose byte +14680 disables the distance bonus

constexpr int32_t kRejected = -2;  // result meaning "do not pick this target"

// Distances are 16-bit angles; this is |value| as the game computes it (negate, then keep the low 16 bits).
uint32_t abs_angle(int32_t value) {
    const int16_t signed_value = static_cast<int16_t>(value);
    return signed_value >= 0 ? static_cast<uint32_t>(signed_value) : (-static_cast<uint32_t>(signed_value)) & 0xFFFF;
}

// Distance bonus: nothing close up, 5 or 10 in the middle bands, nothing far away.
int32_t distance_bonus(int32_t distance) {
    constexpr int32_t kNear = 4095, kMidA = 12287, kMidB = 20479, kFar = 28671;
    if (!(distance > kNear)) return 0;
    if (!(distance >= kMidA)) return 5;
    if (!(distance >= kMidB)) return 10;
    return distance >= kFar ? 0 : 5;
}

}  // namespace

// ai_target_weight @0C07DFE0: weight for acting on `target` at heading `angle`, or -2 to reject it.
// `subject` has its heading word at +12, a mode byte at +32 (1 or 2 limit the reachable angle unless the target is
// blocked), and a role at +1 whose table entry scales a random 0..1 bonus added to the result.
int32_t target_weight(uint32_t subject, uint32_t target, uint32_t angle, ContextPointer context) {
    constexpr int32_t kModeTwoReach = 15473;
    constexpr int32_t kModeOneReach = 17294;
    constexpr int32_t kNearEnough = 20479;
    constexpr int32_t kTooFar = 28671;
    constexpr uint32_t kSubjectHeading = 12;
    constexpr uint32_t kSubjectMode = 32;
    constexpr uint32_t kSubjectRole = 1;
    constexpr uint32_t kTargetSlot = 14;
    constexpr uint32_t kTargetId = 12;
    constexpr uint32_t kCandidateKind = 1;
    constexpr uint8_t kKindOne = 1, kKindTwo = 2;  // the kinds that carry an angle
    constexpr uint32_t kCandidateAngle = 4;
    constexpr uint32_t kControlTargetId = 60;
    constexpr uint32_t kFlagsNoBonus = 14680;

    GuestFrame frame(28);  // four saved words, saved fr12, the return address and one local word
    int32_t bonus = 0;
    const int16_t delta = static_cast<int16_t>(angle - load<uint32_t>(subject + kSubjectHeading));
    const uint32_t reach = abs_angle(delta);
    if (call_game<uint32_t>(kMotionFlagCheck, target) == 0) {
        const uint8_t mode = load<uint8_t>(subject + kSubjectMode);
        if (mode == 2 && static_cast<int32_t>(reach) > kModeTwoReach) return kRejected;
        if (load<uint8_t>(subject + kSubjectMode) == 1 && static_cast<int32_t>(reach) > kModeOneReach) {
            return kRejected;
        }
    }

    const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(target + kTargetSlot)));
    const uint32_t candidate = load<uint32_t>(context.address + kContextCandidates + 4 * slot);
    const uint8_t kind = load<uint8_t>(candidate + kCandidateKind);
    if (kind == kKindOne || kind == kKindTwo) {
        const uint32_t candidate_angle = load<uint32_t>(candidate + kCandidateAngle) & 0xFFFF;
        const uint32_t to_candidate = abs_angle(static_cast<int16_t>(angle - candidate_angle));
        const uint32_t candidate_from_subject =
            abs_angle(static_cast<int16_t>(candidate_angle - load<uint32_t>(subject + kSubjectHeading)));
        const uint32_t control = load<uint32_t>(context.address + kContextControl);
        const uint32_t own_id = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(target + kTargetId)));
        if (load<uint32_t>(control + kControlTargetId) != own_id &&
            !(static_cast<int32_t>(candidate_from_subject) >= kNearEnough) &&
            static_cast<int32_t>(to_candidate) > kTooFar) {
            return kRejected;
        }
        const uint32_t flags = load<uint32_t>(context.address + kContextFlags);
        if (load<int8_t>(flags + kFlagsNoBonus) == 0) {
            bonus = distance_bonus(static_cast<int32_t>(to_candidate));
            if (!(static_cast<int32_t>(reach) >= kNearEnough)) bonus += bonus;
        }
    }

    const uint32_t role = load<uint8_t>(subject + kSubjectRole);
    const float role_weight = static_cast<float>(static_cast<int32_t>(load<uint8_t>(kRoleWeightTable + role)));
    const float roll = role_weight * call_game<float>(kRandomFunction);
    return static_cast<int32_t>(static_cast<uint32_t>(bonus) + op_ftrc(roll));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07DFE0, ai_target_weight, game::player::target_weight)
