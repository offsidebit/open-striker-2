// Evaluation of a move toward an action entry's target for a player: the time at which the entry's object can be
// met (its start time plus whole steps until the object's time at +116) is handed to the evaluator sub_0c0662c6
// together with the player's zone point. The zone record is the AI record's embedded record at +628.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Player, AI and zone records.
constexpr uint32_t kPlayerAi = 3328;   // word: AI record
constexpr uint32_t kAiZone = 628;      // embedded zone record
constexpr uint32_t kAiZoneValue = 552; // word copied into the zone record on success
constexpr uint32_t kZoneValue = 108;   // word
constexpr uint32_t kZoneRestricted = 113;  // s8: 1 asks ai_type_range_flag first
constexpr uint32_t kZoneResultX = 152, kZoneResultZ = 156;  // floats
constexpr uint32_t kZonePointX = 160, kZonePointZ = 164;    // floats

// Action entry (fifth argument).
constexpr uint32_t kEntryObject = 2;   // u16: index into the context's object table
constexpr uint32_t kEntryStart = 4;    // float: start time
constexpr uint32_t kEntryStep = 8;     // float: time per step
constexpr uint32_t kObjectTime = 116;  // float of the object

// Result record (sixth argument).
constexpr uint32_t kResultWord = 0, kResultByte = 4;
constexpr uint32_t kResultX = 8, kResultZ = 12, kResultY = 16, kResultTail = 20, kResultValue = 24;
constexpr uint32_t kResultPointX = 40, kResultPointZ = 44;

constexpr uint32_t kContextObjects = 56;

constexpr uint32_t kRatioRoundUp = 0x0C109E6A;  // ratio_round_up(a, b): whole steps of b in a, rounded up
constexpr uint32_t kRangeFlag = 0x0C067F9C;     // ai_type_range_flag(player) -> non-zero when in range
constexpr uint32_t kEvaluate = 0x0C0662C6;      // ai_plan_pair_contact(player, a, b, entry, time) + &point, result pushed
constexpr uint32_t kCopyVec3 = 0x0C065820;      // vec3_copy_to_0x1c(record, source)

constexpr int32_t kResultRestricted = 8;
constexpr uint8_t kResultMet = 1;

}  // namespace

// ai_evaluate_target_move: returns the evaluator's result (8 without evaluating when the zone is restricted and out of range;
// the result record is then cleared). The zone's result point takes the record's x/z; a result of 1 also copies
// the AI record's +552 word into the zone and the zone point into the record (+0x1C vector, +40/+44).
int32_t evaluate_target_move(uint32_t player, uint32_t a, uint32_t /*unused*/, uint32_t b, ContextPointer context) {
    constexpr uint32_t kLocalB = 0, kLocalA = 4, kLocalObject = 8, kLocalPoint = 12;
    const uint32_t entry = stack_argument(0);
    const uint32_t result = stack_argument(1);
    GuestFrame frame(56);  // five saved registers, two saved floats, the return address and 24 bytes of locals
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t zone = ai + kAiZone;
    store<uint32_t>(frame[kLocalA], a);
    store<uint32_t>(frame[kLocalB], b);
    store<float>(frame[kLocalPoint], load<float>(zone + kZonePointX));
    store<float>(frame[kLocalPoint + 4], 0.0f);
    store<float>(frame[kLocalPoint + 8], load<float>(zone + kZonePointZ));

    const uint32_t objects = load<uint32_t>(context.address + kContextObjects);
    const uint32_t object = load<uint32_t>(objects + 4 * load<uint16_t>(entry + kEntryObject));
    store<uint32_t>(frame[kLocalObject], object);
    const float start = load<float>(entry + kEntryStart);
    const int32_t steps = call_game<int32_t>(kRatioRoundUp, load<float>(object + kObjectTime) - start,
                                             load<float>(entry + kEntryStep));
    const float time = load<float>(entry + kEntryStep) * static_cast<float>(steps) + start;

    int32_t outcome;
    if (load<int8_t>(zone + kZoneRestricted) == 1 && call_game<int32_t>(kRangeFlag, player) == 0) {
        store<float>(result + kResultY, 0.0f);
        store<float>(result + kResultZ, 0.0f);
        store<float>(result + kResultX, 0.0f);
        store<uint32_t>(result + kResultTail, 0);
        store<uint32_t>(result + kResultWord, 0);
        store<uint8_t>(result + kResultByte, 0);
        store<float>(result + kResultValue, 0.0f);
        outcome = kResultRestricted;
    } else {
        {
            const PushedWords pushed{result, frame[kLocalPoint]};
            outcome = call_game<int32_t>(kEvaluate, player, load<uint32_t>(frame[kLocalA]),
                                         load<uint32_t>(frame[kLocalB]), entry, time);
        }
        store<float>(zone + kZoneResultX, load<float>(result + kResultX));
        store<float>(zone + kZoneResultZ, load<float>(result + kResultZ));
    }
    if (static_cast<uint8_t>(outcome) == kResultMet) {
        store<uint32_t>(zone + kZoneValue, load<uint32_t>(ai + kAiZoneValue));
        call_game<void>(kCopyVec3, result, frame[kLocalPoint]);
        store<float>(result + kResultPointX, load<float>(frame[kLocalPoint]));
        store<float>(result + kResultPointZ, load<float>(frame[kLocalPoint + 8]));
    }
    return outcome;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0661C8, ai_evaluate_target_move, game::player::evaluate_target_move)
