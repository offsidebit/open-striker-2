// The factor an AI record's current action contributes when the movement target is computed (its caller,
// ai_finish_class1_move, passes the result on as a float argument). The record's first word points to an action
// descriptor: an id word at +0 and a float factor at +128. Some ids take their factor from records of the match
// context instead, some use a fixed one. What the factor scales is not established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerTeam = 0xD00;        // player: word, its team record
constexpr uint32_t kPlayerFlag13 = 13;         // player: s8, the special case needs it non-zero

constexpr uint32_t kTeamFlag64 = 64;           // team: s8, the special case needs it non-zero
constexpr uint32_t kTeamKey = 52;              // team: word whose low 16 bits must match the record's key
constexpr uint32_t kTeamMode = 24;             // team: u8, modes 1 and 3 exclude the special case

constexpr uint32_t kRecordAction = 0;          // AI record: word, address of the action descriptor
constexpr uint32_t kRecordKey = 120;           // AI record: u16

constexpr uint32_t kActionId = 0;              // action descriptor: word
constexpr uint32_t kActionFactor = 128;        // action descriptor: float

constexpr uint32_t kContextGate = 16;          // match context: address of a word that must be zero
constexpr uint32_t kContextShared = 56;        // match context: record holding three shared descriptors
constexpr uint32_t kSharedFirst = 1364;        // shared record: word, a descriptor address
constexpr uint32_t kSharedSecond = 1372;
constexpr uint32_t kSharedThird = 1376;

constexpr uint32_t kIdReduced = 323;           // takes 95% of its own factor in the special case
constexpr uint32_t kIdExcludedA = 338, kIdExcludedB = 339;
constexpr uint32_t kIdTableBase = 318;         // ids 318..339 have their own rule below

constexpr uint8_t kModeExcludedA = 1, kModeExcludedB = 3;
constexpr float kReducedScale = 0.95f;          // 0x3F733333
constexpr float kFixedFactor = 0x1.AAAAA8p+0f;  // 1.66666651 (0x3FD55554), one ulp below 5/3

float own_factor(uint32_t action) { return load<float>(action + kActionFactor); }

float shared_factor(uint32_t context, uint32_t slot) {
    const uint32_t shared = load<uint32_t>(context + kContextShared);
    return own_factor(load<uint32_t>(shared + slot));
}

}  // namespace

// ai_action_factor @0C06E6E4. The special case: the player's flag +13 and its team's flag +64 are set, the team's key
// matches the record's, the context's gate word is zero, the action is neither 338 nor 339 and the team mode is
// neither 1 nor 3 - then the action's own factor, times 0.95 for id 323. Otherwise the id decides, by the
// original's jump table over id - 318 (unsigned, so smaller ids fall to the default):
//   0..7 and 20..21 -> 1.6666665;  8..10, 11..13, 14..17 -> the first, second, third shared descriptor's factor;
//   18..19 and anything else -> the action's own factor.
float ai_action_factor(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    const bool special = load<int8_t>(player + kPlayerFlag13) != 0 && load<int8_t>(team + kTeamFlag64) != 0 &&
                         (load<uint32_t>(team + kTeamKey) & 0xFFFF) == load<uint16_t>(record + kRecordKey) &&
                         load<uint32_t>(load<uint32_t>(context.address + kContextGate)) == 0 &&
                         load<uint32_t>(load<uint32_t>(record + kRecordAction) + kActionId) != kIdExcludedA &&
                         load<uint32_t>(load<uint32_t>(record + kRecordAction) + kActionId) != kIdExcludedB &&
                         load<uint8_t>(team + kTeamMode) != kModeExcludedA &&
                         load<uint8_t>(team + kTeamMode) != kModeExcludedB;
    if (special) {
        const uint32_t action = load<uint32_t>(record + kRecordAction);
        const float factor = own_factor(action);
        if (load<uint32_t>(action + kActionId) != kIdReduced) return factor;
        return factor * kReducedScale;
    }

    const uint32_t index = load<uint32_t>(load<uint32_t>(record + kRecordAction) + kActionId) - kIdTableBase;
    if (index <= 7 || index == 20 || index == 21) return kFixedFactor;
    if (index <= 10) return shared_factor(context.address, kSharedFirst);
    if (index <= 13) return shared_factor(context.address, kSharedSecond);
    if (index <= 17) return shared_factor(context.address, kSharedThird);
    return own_factor(load<uint32_t>(record + kRecordAction));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06E6E4, ai_action_factor, game::player::ai_action_factor)
