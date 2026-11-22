// AI reposition test (tentative name from the original analysis: ai_check_reposition). `player` is the AI record,
// `other` the player record it controls. Many vetoes (ball ownership, special ids, the motion code's flags in the
// motion table, team and control flags) return 0; otherwise the result is 1. The context object is r14. Field
// meanings are not established beyond what the code shows; offsets are written out.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextController = 16;
constexpr uint32_t kContextObjects = 56;
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextControls = 84;
constexpr uint32_t kContextPlayers = 196;     // 22 player records
constexpr uint32_t kPlayerTableBytes = 88;

constexpr uint32_t kWorldCount = 4;           // word
constexpr uint32_t kWorldOwner = 14504;       // word: side that owns the ball
constexpr uint32_t kWorldEntry = 15496;       // word: entry pointer (kind byte +17)
constexpr uint32_t kMatchFlag = 4;            // word
constexpr uint32_t kMatchSideA = 60;          // word; -2 means none
constexpr uint32_t kMatchSideB = 68;          // word
constexpr uint32_t kControllerSide = 16;      // word; -2 means none
constexpr int32_t kNone = -2;
constexpr uint32_t kTeamBusy = 192;           // s8
constexpr uint32_t kControlFlag = 34;         // s8

constexpr uint32_t kAiEntry = 4;              // word: entry (kind byte +24)
constexpr uint32_t kAiPaired = 112, kAiActive = 113;  // s8
constexpr uint32_t kAiByte135 = 135;          // s8
constexpr uint32_t kAiMotion = 138;           // byte: motion code
constexpr uint32_t kAiObjectId = 140;         // u16
constexpr uint32_t kAiLinked = 208;           // byte

constexpr uint32_t kPlayerSide = 12;          // s8
constexpr uint32_t kPlayerBusy = 13;          // s8
constexpr uint32_t kPlayerTeam = 14;          // s8
constexpr uint32_t kPlayerId = 68;            // s16
constexpr uint32_t kPlayerWindow = 1184;      // float
constexpr uint32_t kPlayerProfile = 3328;
constexpr uint32_t kProfileMarked = 763;      // s8
constexpr int32_t kSpecialId = 506;

constexpr uint32_t kMotionFlags = 0x0C12BF13;  // byte +3 of the 4-byte motion table entries
constexpr uint8_t kMotionNoReposition = 0x40;
constexpr uint32_t kNeighbourActive = 0x0C067F06;  // ai_group_has_ready_player(ai, player) -> 1 when a neighbour is active

bool side_matches(int32_t value, int32_t side) { return value == kNone || value == side; }

}  // namespace

// ai_should_reposition @0C06D860: 1 when the player should reposition, else 0.
int32_t should_reposition(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr float kNearWindow = 6.0f;
    constexpr int32_t kMinCount = 8;
    const uint32_t ctx = context.address;
    GuestFrame frame(24);  // three saved registers, the return address and two local words
    const auto world = [ctx] { return load<uint32_t>(ctx + kContextWorld); };

    if (load<uint8_t>(ai + kAiLinked) == 1 &&
        load<uint8_t>(load<uint32_t>(ai + kAiEntry) + 24) == 1 && load<int8_t>(ai + kAiActive) == 0 &&
        load<int8_t>(ai + kAiPaired) == 1) {
        return 0;
    }
    if (load<uint8_t>(ai + kAiMotion) == 6) return 0;
    if (load<int32_t>(world() + kWorldOwner) == load<int8_t>(player + kPlayerSide) &&
        load<uint8_t>(ai + kAiMotion) == 1) {
        const uint32_t object =
            load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * load<uint16_t>(ai + kAiObjectId));
        if (load<uint8_t>(object + 17) == 17) return 0;
    }
    if (load<int16_t>(player + kPlayerId) != kSpecialId && load<int8_t>(ai + kAiByte135) == 0 &&
        load<uint8_t>(load<uint32_t>(world() + kWorldEntry) + 17) == 15 &&
        load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSideB) == load<int8_t>(player + kPlayerSide) &&
        !(load<int32_t>(world() + kWorldCount) >= kMinCount)) {
        return 0;
    }
    if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchFlag) == 1) return 0;

    // While busy, the first marked player (or special id within the near window) must be this one.
    if (load<int8_t>(player + kPlayerBusy) != 0) {
        for (uint32_t offset = 0; offset < kPlayerTableBytes; offset += 4) {
            const uint32_t member = load<uint32_t>(ctx + kContextPlayers + offset);
            const bool marked = load<int8_t>(load<uint32_t>(member + kPlayerProfile) + kProfileMarked) == 1 ||
                                (load<int16_t>(member + kPlayerId) == kSpecialId &&
                                 kNearWindow > load<float>(member + kPlayerWindow));
            if (!marked) continue;
            if (member != player) return 0;
            break;
        }
    }

    const uint32_t match = load<uint32_t>(ctx + kContextMatch);
    store<uint32_t>(frame[0], match);
    const int32_t sideA = load<int32_t>(match + kMatchSideA);
    store<int32_t>(frame[4], sideA);
    bool checkMotion = true;
    if (side_matches(sideA, load<int8_t>(player + kPlayerSide))) {
        const int32_t controllerSide = load<int32_t>(load<uint32_t>(ctx + kContextController) + kControllerSide);
        if (controllerSide == kNone ||
            load<int32_t>(load<uint32_t>(ctx + kContextController) + kControllerSide) ==
                load<int8_t>(player + kPlayerSide)) {
            if (call_game<int32_t>(kNeighbourActive, ai, player) != 1) checkMotion = false;
        }
    }
    if (checkMotion) {
        const int8_t flags = load<int8_t>(kMotionFlags + 4 * load<uint8_t>(ai + kAiMotion));
        if ((flags & kMotionNoReposition) != 0) return 0;
        const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
        if (load<int8_t>(team + kTeamBusy) == 0) {
            const uint8_t motion = load<uint8_t>(ai + kAiMotion);
            if (motion == 1 || motion == 26 || motion == 24) return 0;
        }
    }

    if (load<int8_t>(player + kPlayerBusy) != 0) return 1;
    const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * load<int8_t>(player + kPlayerTeam));
    return load<int8_t>(control + kControlFlag) == 0 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06D860, ai_should_reposition, game::player::should_reposition)
