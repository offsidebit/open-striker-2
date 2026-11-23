// Presentation sub-state 1 (the other handlers of the table at 0C1345E0 are in gfx/mode_states.cpp), run on
// the match controller (match_record.h): its match state holds the sub-state (s16 at +0x0E), its word +0x20
// the record of the mode value and +0x24 the HUD display record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

// The controller words used here besides the match record (+0x0C) and the match state (+0x34).
uint32_t mode_record(ContextPointer context) { return load<uint32_t>(context.address + 0x20); }
uint32_t display_record(ContextPointer context) { return load<uint32_t>(context.address + 0x24); }

constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;   // gfx_set_slot_position(slot, x, y)
constexpr uint32_t kFadeStub = 0x0C116C44;          // scene_fade_hook_noop(a, b, c): an empty stub
constexpr uint32_t kStoreModeValue = 0x0C0F9554;    // engine_state_store_mode_value(record)
constexpr uint32_t kClearDisplay = 0x0C092FD0;      // util_clear_state_word(display record)
constexpr uint32_t kUpdateSlots = 0x0C0AC22C;       // match_update_slot_roles(first slot is current)
constexpr uint32_t kReadStateBytes = 0x0C0F94FA;    // player_read_state_bytes(record)
constexpr uint32_t kResetSoundQueues = 0x0C0765CA;  // snd_queues_reset()
constexpr uint32_t kHandlers = 0x0C1345E0;          // sub-state handlers, indexed by the sub-state
constexpr uint32_t kSubstate = 0x0E;                // s16 in the match state

}  // namespace

// mode_substate_prepare (0C097C24): puts slots 2 and 3 at the origin, stores the mode value, clears the display
// record, calls match_update_slot_roles with 1 when the match record's current slot is 0, clears the flags word of the
// other side's slot (1 - current), refreshes the player state bytes and resets the sound queues; then
// advances the sub-state and runs the new sub-state's handler at once (a tail call through the table).
void mode_substate_prepare(ContextPointer context) {
    constexpr uint32_t kFadeA = 0x3000, kFadeB = 0xF00;
    const MatchContext match(context);
    {
        // Saved pr.
        GuestFrame frame(4);
        call_game(kSetSlotPosition, 2, 0, 0);
        call_game(kSetSlotPosition, 3, 0, 0);
        call_game(kFadeStub, kFadeA, kFadeB, 0);
        call_game(kStoreModeValue, mode_record(context));
        call_game(kClearDisplay, display_record(context));
        call_game(kUpdateSlots, MatchRecord(context).current_slot() == 0 ? 1u : 0u);
        const MatchRecord record(context);
        const uint32_t otherSide = static_cast<uint32_t>(1 - record.current_slot());
        store<uint32_t>(record.slot_at(otherSide) + SlotRecord::kFlags, 0);
        call_game(kReadStateBytes, mode_record(context));
        call_game(kResetSoundQueues);
    }
    const uint32_t state = match.match_state();
    store<int16_t>(state + kSubstate, static_cast<int16_t>(load<int16_t>(state + kSubstate) + 1));
    // The match state is looked up again, as the original does.
    const int16_t substate = load<int16_t>(match.match_state() + kSubstate);
    tail_call_game(load<uint32_t>(kHandlers + 4 * static_cast<uint32_t>(static_cast<int32_t>(substate))), context);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C097C24, mode_substate_prepare, game::match::mode_substate_prepare)
