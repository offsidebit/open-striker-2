// The AI's action chain: a series of checks on a player and its partner that either return early or start a state.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextTeamRecord = 40;      // in the context: address of a record with per-slot tables
constexpr uint32_t kContextOtherRecord = 8;      // in the context: address of a record of per-slot words
constexpr uint32_t kSlotIndexOffset = 12;        // signed byte of a player: its slot index
constexpr uint32_t kOwnerOffset = 0xD00;         // word of a player: address of the record it points to (3328)
constexpr uint32_t kBusyHalfword = 68;           // halfword of a player: non-zero while it is busy
constexpr uint32_t kOwnerBusyByte = 65;          // byte of the owner record: non-zero while it is busy
constexpr uint32_t kSlotFlagTable = 320;         // in the team record: one word per slot, zero = slot unusable
constexpr uint32_t kSlotValueTable = 408;        // in the team record: one word per slot, passed to the new state
constexpr uint32_t kOtherSlotTable = 204;        // in the other record: one word per slot
constexpr uint32_t kPairMask = 0x15400;          // mask handed to the pair lookup
constexpr uint32_t kBallContactCode = 10;        // owner status codes that end the chain early
constexpr uint32_t kBallLostCode = 18;
constexpr uint32_t kStateAlone = 18;             // code handed to the new state when no pair matched
constexpr uint32_t kStatePaired = 19;            // ... when the pair lookup found something

constexpr uint32_t kReactionCheck = 0x0C06FBD4;  // ai_roll_reaction (ai/actions.cpp)
constexpr uint32_t kZoneEntryCheck = 0x0C06FCC0;
constexpr uint32_t kGoalkeeperZoneCheck = 0x0C06FE5C;
constexpr uint32_t kPassBlockCheck = 0x0C06FFE8;
constexpr uint32_t kCoverStateCheck = 0x0C070204;
constexpr uint32_t kOwnerStatusFunction = 0x0C0E52C2;  // player_get_field78_active(owner record)

}  // namespace

// Runs the five checks in order, returning the first non-zero result; then a series of cheap early-outs, each of which
// returns the value its test left behind (the slot index, or a fixed field offset); finally starts a state for the
// pair with code 18 or 19 through the shared state entry (a tail call).
int32_t check_action_chain(uint32_t player, uint32_t partner, ContextPointer context) {
    uint32_t code = kStateAlone;
    {
        GuestFrame frame(12);  // two saved registers and the return address
        int32_t result = call_game<int32_t>(kReactionCheck, player, partner);
        if (result != 0) return result;
        // The zone-entry check takes only the partner (it reads no second argument).
        result = call_game<int32_t>(kZoneEntryCheck, partner);
        if (result != 0) return result;
        result = call_game<int32_t>(kGoalkeeperZoneCheck, player, partner);
        if (result != 0) return result;
        result = call_game<int32_t>(kPassBlockCheck, player, partner);
        if (result != 0) return result;
        result = call_game<int32_t>(kCoverStateCheck, player, partner);
        if (result != 0) return result;

        const uint32_t team = load<uint32_t>(context.address + kContextTeamRecord);
        int32_t slot = load<int8_t>(partner + kSlotIndexOffset);
        const uint32_t flagIndex = static_cast<uint32_t>(slot) << 2;
        if (load<uint32_t>(team + kSlotFlagTable + flagIndex) == 0) return static_cast<int32_t>(flagIndex);
        if (load<int16_t>(partner + kBusyHalfword) != 0) return kBusyHalfword;
        if (load<int8_t>(load<uint32_t>(partner + kOwnerOffset) + kOwnerBusyByte) != 0) return kOwnerBusyByte;

        const uint32_t status = call_game<uint32_t>(kOwnerStatusFunction, load<uint32_t>(partner + kOwnerOffset));
        const uint32_t otherRecord = load<uint32_t>(context.address + kContextOtherRecord);
        slot = load<int8_t>(partner + kSlotIndexOffset);
        if (load<uint32_t>(otherRecord + kOtherSlotTable) == static_cast<uint32_t>(slot)) return slot;
        if ((status & 0xFF) == kBallContactCode) return kBallContactCode;
        if ((status & 0xFF) == kBallLostCode) return kBallLostCode;

        slot = load<int8_t>(partner + kSlotIndexOffset);
        const uint32_t key = static_cast<uint32_t>(slot);
        if (key == load<uint32_t>(team) || key == load<uint32_t>(team + 4)) {
            if (call_game<int32_t>(refs::kPairGetField, team, key, kPairMask) != 0) code = kStatePaired;
        }
    }
    const int32_t slot = load<int8_t>(partner + kSlotIndexOffset);
    const uint32_t team = load<uint32_t>(context.address + kContextTeamRecord);
    const uint32_t value = load<uint32_t>(team + kSlotValueTable + (static_cast<uint32_t>(slot) << 2));
    return tail_call_game<int32_t>(refs::kEnterState, player, partner, value, code);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06FAF4, ai_check_action_chain, game::player::check_action_chain)
