// Dispatch of the animation-key handlers: a kind byte selects one of seven handler tables and one of the owner's
// selector bytes (+160 .. +166); the selector picks the handler in that table (entry 0 of every table is empty).
// The handlers are the player_anim_* / player_select_action_* key functions.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

struct KindEntry {
    uint32_t selectorOffset;   // byte of the owner selecting the handler
    uint32_t handlers;         // table of handler addresses
};

// Kinds 0, 1, 2, 3, 4, 7 and 8; any other kind uses the entry of kind 0.
KindEntry kind_entry(uint32_t kind) {
    switch (kind) {
        case 1: return {161, 0x0C199E8C};
        case 2: return {162, 0x0C199EA8};
        case 3: return {163, 0x0C199EC4};
        case 4: return {164, 0x0C199EDC};
        case 7: return {165, 0x0C199F04};
        case 8: return {166, 0x0C199F1C};
        default: return {160, 0x0C199E5C};
    }
}

}  // namespace

// snd_dispatch_kind: `state` (the stack argument) points at the kind byte. When the owner's selector for that kind
// is 0 the kind falls back to 0; then the handler chosen by the (re-read) kind and its selector is called with the
// other arguments unchanged, and its result returned.
uint32_t dispatch_anim_kind(uint32_t first, uint32_t second, uint32_t owner, uint32_t fourth) {
    const uint32_t state = stack_argument(0);
    GuestFrame frame(16);   // three saved registers and pr
    if (load<uint8_t>(owner + kind_entry(load<uint8_t>(state)).selectorOffset) == 0) store<uint8_t>(state, 0);
    const KindEntry entry = kind_entry(load<uint8_t>(state));
    const uint32_t handler = load<uint32_t>(entry.handlers + 4 * load<uint8_t>(owner + entry.selectorOffset));
    return call_game<uint32_t>(handler, first, second, owner, fourth);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0ED614, anim_key_dispatch, game::engine::dispatch_anim_kind)
