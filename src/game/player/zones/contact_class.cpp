// Contact classification and stance choice of the player code.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kIsKick = 0x0C0BC3BC;         // player_anim_is_kick(player)
constexpr uint32_t kTurningFast = 0x0C0E50C4;    // player_is_turning_fast(player): low byte 1 when fast
constexpr uint32_t kPlayerTeamRecord = 3328;
constexpr uint32_t kPlayerPositionX = 1136, kPlayerPositionZ = 1144;
constexpr uint32_t kPlayerSlotIndex = 14;        // s8: index into the match context's slot-record table at +76
constexpr uint32_t kCtxSlotRecords = 76;

}  // namespace

// Classifies how the player stands to the ball at its slot: 0 = not in reach, 1 and 2 two kinds of contact. The
// player's float +1144 must be below 9.1 in magnitude; the slot record's pair (+752, +76) gives a lateral range 3 (or
// 5 when the first test fails) units wide that the player's +1136 is compared with to select byte +60 or +61 of the
// slot record, which has to be 2. With the first range the contact kind comes from the type byte (+16) of the
// team's record +628 (1 or 2 give 1, 7 asks player_anim_is_kick, anything else gives 2); with the second range the
// result also depends on how fast the player turns, and the difference of the team's halfwords +124/+244 has to be
// below 8191 in either case.
int32_t player_classify_contact(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamTurnA = 244, kTeamTurnB = 124, kTeamRecord = 628;
    constexpr uint32_t kSlotRange = 752, kSlotScale = 76, kSlotModeA = 60, kSlotModeB = 61;
    constexpr uint32_t kRecordType = 16;
    constexpr int32_t kTurnLimit = 8191;
    constexpr uint32_t kFrameBytes = 12;
    const float kSidewaysLimit = float_from_bits(0x41119999);  // 9.1
    const float kRangeA = float_from_bits(0x40400000), kRangeB = float_from_bits(0x40A00000);
    const float kSpeedBoundary = float_from_bits(0x40723D70);  // 3.785
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * static_cast<uint32_t>(
                                             static_cast<int32_t>(load<int8_t>(player + kPlayerSlotIndex))));
    const uint32_t record = load<uint32_t>(team + kTeamRecord);
    const int32_t turn = static_cast<int16_t>(load<int16_t>(team + kTeamTurnB) - load<int16_t>(team + kTeamTurnA));
    const uint32_t turn_size = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
    const auto in_range = [&](float range) {
        const float reach = load<float>(slot + kSlotRange) + load<float>(slot + kSlotScale) * range;
        return load<int8_t>(slot + (load<float>(player + kPlayerPositionX) > reach ? kSlotModeA : kSlotModeB));
    };
    if (!(kSidewaysLimit > std::fabs(load<float>(player + kPlayerPositionZ)))) return 0;
    if (in_range(kRangeA) == 2) {
        if (static_cast<int32_t>(turn_size) >= kTurnLimit) return 1;
        switch (load<uint8_t>(record + kRecordType)) {
        case 1:
        case 2:
            return 1;
        case 7:
            return call_game<int32_t>(kIsKick, player) != 0 ? 2 : 1;
        default:
            return 2;
        }
    }
    if (!(kSidewaysLimit > std::fabs(load<float>(player + kPlayerPositionZ)))) return 0;
    if (in_range(kRangeB) != 2) return 0;
    if (static_cast<int32_t>(turn_size) >= kTurnLimit) return 0;
    if (load<float>(player + kPlayerPositionZ) > kSpeedBoundary) {
        if (static_cast<int8_t>(call_game<int32_t>(kTurningFast, player)) == 0) return 0;
    }
    if (kSpeedBoundary > load<float>(player + kPlayerPositionZ)) {
        if (static_cast<int8_t>(call_game<int32_t>(kTurningFast, player)) == 1) return 0;
    }
    return call_game<int32_t>(kIsKick, player) != 0 ? 2 : 1;
}

// Picks the stance byte (+205) of a player from its action byte (+204) and the other player's kind byte (+14): action
// 4 gives 2 with a 35 percent chance and 1 otherwise, the actions 23, 31, 1 and 30 give 0, 29 and 8 give 3 or 4,
// anything else rolls 50 percent for 0 and otherwise gives 3 for the actions 24, 25, 7, 26 and 28 (or kind 1) and 4
// for the rest. In the match phase 9 it then forces 8 when a slot of the controlled pair is the next in the queue
// and free, else 7.
void player_choose_stance(uint32_t player, ContextPointer context) {
    constexpr uint32_t kCtxState = 8, kStateSlot = 176, kCtxClock = 52, kClockPhase = 16, kCtxQueue = 24;
    constexpr uint32_t kCtxSlots = 12, kSlotsFirst = 36, kSlotSize = 36, kSlotBusy = 24;
    constexpr uint32_t kQueueFirst = 8, kQueueSecond = 9, kQueueNext = 125;
    constexpr uint32_t kPlayerAction = 204, kPlayerStance = 205, kLinkedKind = 14;
    constexpr uint32_t kFrameBytes = 12;
    constexpr int16_t kPhaseNine = 9;
    const float kLikely = float_from_bits(0x3EB33333), kHalf = float_from_bits(0x3F000000);
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t linked = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateSlot)));
    const uint32_t action = load<uint8_t>(player + kPlayerAction);
    const auto set_stance = [&](uint8_t value) { store<uint8_t>(player + kPlayerStance, value); };
    const auto by_link = [&](bool zero_gives_three) {
        const bool zero = load<int8_t>(linked + kLinkedKind) == 0;
        set_stance(zero == zero_gives_three ? 3 : 4);
    };
    if (action == 4) {
        const float roll = call_game<float>(refs::kRandomAbs);
        set_stance(kLikely > roll ? 2 : 1);
    } else if (action == 23 || action == 31 || action == 1 || action == 30) {
        set_stance(0);
    } else if (action == 29 || action == 8) {
        by_link(true);
    } else {
        const float roll = call_game<float>(refs::kRandomAbs);
        if (kHalf > roll) {
            set_stance(0);
        } else {
            const uint32_t again = load<uint8_t>(player + kPlayerAction);
            if (again == 24 || again == 25 || again == 7 || again == 26 || again == 28) {
                by_link(true);
            } else if (load<int8_t>(linked + kLinkedKind) == 1) {
                set_stance(3);
            } else {
                set_stance(4);
            }
        }
    }
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) != kPhaseNine) return;
    const uint32_t queue = load<uint32_t>(context.address + kCtxQueue);
    const uint32_t first = load<uint8_t>(queue + kQueueFirst);
    const uint32_t second = load<uint8_t>(queue + kQueueSecond);
    const uint32_t next = load<uint8_t>(queue + kQueueNext);
    const uint32_t slots = load<uint32_t>(context.address + kCtxSlots) + kSlotsFirst;
    if (next == first + 1 && load<int8_t>(slots + kSlotSize * first + kSlotBusy) == 0) {
        set_stance(8);
    } else if (next == second + 1 && load<int8_t>(slots + kSlotSize * second + kSlotBusy) == 0) {
        set_stance(8);
    } else {
        set_stance(7);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BB166, player_classify_contact, game::player::player_classify_contact)
VS2_GAME_FUNCTION(0x0C0BA7F4, player_choose_stance, game::player::player_choose_stance)
