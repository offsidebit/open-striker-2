// Entering the generic "state 7" of a player, gated by the match phase: in the listed phases the call does nothing.
// The context (r14) is a ContextPointer; its +0x34 record holds the phase as a signed 16-bit word at +0x10.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextPhaseRecord = 52;   // context word: record holding the phase
constexpr uint32_t kPhaseCode = 16;            // signed 16-bit phase code in that record
constexpr uint32_t kStateCode = 197;           // byte: the player's state code
constexpr uint32_t kStateActive = 40;          // byte: set to 1 on entry
constexpr uint32_t kStateValue = 28;           // word: the entry value, low 16 bits
constexpr uint32_t kEntryCode = 199;           // byte: the entry code
constexpr uint32_t kEntryCounter = 49;         // byte: cleared on entry
constexpr uint8_t kStateSeven = 7;
constexpr int32_t kEnteredResult = 49;         // what the original leaves in r0 after a successful entry
constexpr uint32_t kSyncStateFlag = 0x0C068F28;  // player_sync_state_flag(player, other)

bool phase_blocks_entry(int32_t phase) {
    switch (phase) {
        case 0:
        case 1:
        case 3:
        case 4:
        case 5:
        case 7:
        case 8:
        case 9: return true;
        default: return false;
    }
}

}  // namespace

// Returns the blocking phase code when the phase forbids the entry, else 49 (both are what the original leaves in r0).
int32_t enter_state(uint32_t player, uint32_t other, uint32_t value, uint32_t code, ContextPointer context) {
    GuestFrame frame(16);  // saved r13, return address and two local words
    const uint32_t phaseRecord = load<uint32_t>(context.address + kContextPhaseRecord);
    const int32_t phase = load<int16_t>(phaseRecord + kPhaseCode);
    if (phase_blocks_entry(phase)) return phase;

    store<uint8_t>(player + kStateCode, kStateSeven);
    call_game<void>(kSyncStateFlag, player, other);
    store<uint8_t>(player + kStateActive, 1);
    store<uint32_t>(player + kStateValue, value & 0xFFFF);
    store<uint8_t>(player + kEntryCode, static_cast<uint8_t>(code));
    store<uint8_t>(player + kEntryCounter, 0);
    return kEnteredResult;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07030E, player_enter_state, game::player::enter_state)
