// The weight an AI state record gives an action record: the action's own factor, scaled by one of the record's six
// rates (+600..+620) chosen by the action's kind, or replaced by fixed values for a few action codes.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInRange = 0x0C067F9C;  // ai_type_range_flag(player) -> 1 when in range for its object kind

// Fields of the AI state record.
constexpr uint32_t kStatePlayer = 0x00;         // pointer to the player
constexpr uint32_t kStateRates = 600;           // six floats
constexpr uint32_t kStateActionIndex = 768;     // u16: index of its current action in MatchContext::object_array

// Fields of the player.
constexpr uint32_t kPlayerSlot = 12;            // s8
constexpr uint32_t kPlayerTeamSlot = 14;        // s8: index into MatchContext::team
constexpr uint32_t kPlayerActionIndex = 68;     // s16: index of the player's action in MatchContext::object_array

// Fields of an action record.
constexpr uint32_t kActionCode = 0;             // word
constexpr uint32_t kActionKind = 17;            // u8
constexpr uint32_t kActionFactor = 88;          // float

// Other records.
constexpr uint32_t kContextSideRecord = 24;     // context: pointer to a record whose u8 +8 is a team code
constexpr uint32_t kSideRecordCode = 8;
constexpr uint32_t kContextPhaseRecord = 52;    // context: pointer to a record whose s16 +16 is a phase
constexpr uint32_t kPhaseRecordPhase = 16;
constexpr uint32_t kStateCounter = 184;         // word of the match state record
constexpr uint32_t kTeamCode = 0;               // s8 of a team record
constexpr uint32_t kTeamFlag = 796;             // word of a team record
constexpr uint32_t kWorldFocusSlot = 14504;     // word of the world: a player slot
constexpr uint32_t kWorldFocusRecord = 15496;   // pointer of the world: a record whose word +0 is an action code
constexpr uint32_t kWorldFlag = 14680;          // s8 of the world

}  // namespace

// ai_action_weight @0C0E25F4: the weight of `action` for AI state record `record`. `previous` is returned unchanged
// for an action of kind 24 outside phase 6 - the weight the caller had before.
float ai_action_weight(uint32_t record, uint32_t action, float previous, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 24;  // four registers, fr15 and pr
    constexpr float kRangeScale = 0x1.b33332p-1f;       // 0.85 (0x3F599999)
    constexpr float kTeamFlagScale = 0x1.bd70a2p-1f;    // 0.87 (0x3F5EB851)
    constexpr float kCode509Scale = 0x1.199998p+1f;     // 2.2 (0x400CCCCC)
    constexpr float kKind14Scale = 0.65f;
    constexpr float kKind23Scale = 0.9f;
    constexpr float kCode286Weight = 0.7f;
    constexpr float kOnePointTwo = 0x1.333332p+0f;      // 1.2 (0x3F999999)
    constexpr float kOnePointOne = 0x1.199998p+0f;      // 1.1 (0x3F8CCCCC)
    constexpr float kOnePointThree = 1.3f;
    constexpr float kOnePointFour = 1.4f;
    constexpr int32_t kCounterLimit = 240;
    constexpr int16_t kPhaseHalved = 6;

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t player = load<uint32_t>(record + kStatePlayer);
    const auto rate = [&](uint32_t index) { return load<float>(record + kStateRates + 4 * index); };
    const auto code = [&] { return load<uint32_t>(action + kActionCode); };
    const auto base = [&] { return load<float>(action + kActionFactor); };
    const auto scaled = [&](float scale) { return base() * scale; };
    const auto code_between = [&](uint32_t first, uint32_t last) { return code() >= first && code() <= last; };
    const auto action_kind = [&](uint32_t objects, uint32_t index) {
        return load<uint8_t>(load<uint32_t>(objects + 4 * index) + kActionKind);
    };

    switch (load<uint8_t>(action + kActionKind)) {
        case 2: return scaled(rate(1));
        case 10:
        case 6: return scaled(rate(4));
        case 13: return scaled(rate(0));
        case 3: {
            const uint32_t c = code();
            return scaled(rate(c == 17 || c == 18 || c == 25 || c == 26 ? 1 : 2));
        }
        case 7: {
            // While the match state's word +184 is at most 240, a team whose code matches the side record and whose
            // flag is set gets a fixed scale.
            if (load<int32_t>(ctx.state() + kStateCounter) <= kCounterLimit) {
                const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamSlot));
                const uint32_t sideRecord = load<uint32_t>(context.address + kContextSideRecord);
                const int32_t sideCode = load<uint8_t>(sideRecord + kSideRecordCode);
                if (sideCode == load<int8_t>(team + kTeamCode) && load<uint32_t>(team + kTeamFlag) != 0) {
                    return scaled(kTeamFlagScale);
                }
            }
            const uint32_t c = code();
            return scaled(rate(c == 59 || c == 60 ? 4 : 5));
        }
        case 8: {
            const uint32_t current =
                load<uint32_t>(ctx.object_array() + 4 * load<uint16_t>(record + kStateActionIndex));
            const uint8_t currentKind = load<uint8_t>(current + kActionKind);
            if (call_game<int32_t>(kInRange, player) != 1) return base();
            if (currentKind == 34 || currentKind == 70 || load<uint32_t>(current + kActionCode) == 66) {
                return scaled(kRangeScale);
            }
            return base();
        }
        case 15:
            if (code() == 508) return scaled(1.0f + 1.0f);
            if (code() == 509) return scaled(kCode509Scale);
            return base();
        case 14: return code_between(364, 368) ? scaled(kKind14Scale) : base();
        case 23: return code_between(369, 377) ? scaled(kKind23Scale) : base();
        case 61:
            if (code() == 286) return kCode286Weight;
            if (code_between(897, 899)) {
                return load<int8_t>(ctx.world() + kWorldFlag) != 0 ? base() : kRangeScale;
            }
            return base();
        case 4: {
            // Only while the record's current action or the player's own is of kind 9 or 17; the weight is then fixed,
            // a step lower when the world's focus is this player doing this very action.
            const uint32_t objects = ctx.object_array();
            const uint8_t currentKind = action_kind(objects, load<uint16_t>(record + kStateActionIndex));
            const int32_t playerAction = load<int16_t>(player + kPlayerActionIndex);
            const uint8_t playerKind = action_kind(objects, static_cast<uint32_t>(playerAction));
            if (!(currentKind == 9 || currentKind == 17 || playerKind == 9 || playerKind == 17)) return base();
            const auto focused = [&] {
                const uint32_t world = ctx.world();
                return load<uint32_t>(world + kWorldFocusSlot) ==
                           static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot))) &&
                       load<uint32_t>(load<uint32_t>(world + kWorldFocusRecord)) == code();
            };
            const uint32_t c = code();
            if (c == 71 || c == 79 || c == 72 || c == 80) return focused() ? kOnePointTwo : kOnePointFour;
            if (c == 73 || c == 81) return focused() ? kOnePointOne : kOnePointThree;
            if (c == 75 || c == 82 || c == 76 || c == 83) return focused() ? 1.0f : kOnePointTwo;
            return base();
        }
        case 24:
            if (load<int16_t>(load<uint32_t>(context.address + kContextPhaseRecord) + kPhaseRecordPhase) ==
                kPhaseHalved) {
                return scaled(0.5f);
            }
            return previous;
        default: return base();
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E25F4, ai_action_weight, game::player::ai_action_weight)
