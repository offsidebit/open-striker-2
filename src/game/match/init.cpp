// match_init: the one-time set-up of a match - validates the save block,
// points the controller at its state blocks, seeds the random generator,
// initialises the slot, player, effect and net tables, enters phase 4 and
// sets the scoring globals to their defaults. The globals' meanings are named
// only where other rewrites established them.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "player/functions.h"
#include "save/functions.h"

namespace vs2::game::match {

void init_match(ContextPointer context) {
    constexpr uint32_t kNoop116C44 = 0x0C116C44;        // scene_fade_hook_noop(a, b, c)

    constexpr uint32_t kMatchState = 52;                // controller: pointer to the match state
    constexpr uint32_t kRecordPointer = 12, kBlockPointer = 92, kFlagPointer = 96;    // controller pointers
    constexpr uint32_t kRecordBlock = 18376, kSecondBlock = 20964;                     // offsets in the controller
    constexpr uint32_t kNetObjects = 0x0C2DDF60;        // four 28-byte net objects
    constexpr uint32_t kNetPointers = 0x0C2DDFD0;       // their pointers (see goal_net.cpp)
    constexpr uint32_t kNetObjectSize = 28, kNetCount = 4;
    constexpr int32_t kStartPhase = 4;
    constexpr int32_t kUnsetSide = -2, kFirstCountdown = -10;
    constexpr uint32_t kNoopA = 12288, kNoopB = 768;

    game::SavedMacl macl;    // pushed on entry, popped on exit
    GuestFrame frame(36);    // r8..r13, pr, macl and the seed word
    const auto state = [&]() { return load<uint32_t>(context.address + kMatchState); };

    store<uint8_t>(0x0C2D82B2, 0);
    store<uint32_t>(state() + 44, 0);
    store<uint8_t>(0x0C2E46F7, 0);
    call::save_validate_block();
    call::match_init_hook_noop();

    store<uint32_t>(context.address + kBlockPointer, context.address + kSecondBlock);
    store<uint32_t>(load<uint32_t>(context.address + kBlockPointer), 0);
    const uint32_t flag = context.address + kSecondBlock + 4;
    store<uint32_t>(context.address + kFlagPointer, flag);
    store<uint32_t>(flag, 1);
    store<uint32_t>(context.address + kRecordPointer, context.address + kRecordBlock);
    call::match_init_state_block();

    store<int32_t>(0x0C25B758, kFirstCountdown);
    call::hud_read_clock_word(frame[0]);
    call::rand_seed_mul(load<uint32_t>(frame[0]));
    call_game(kNoop116C44, kNoopA, kNoopB, 0u);
    call::gfx_set_slot_position(2, 0, 0);
    call::gfx_set_slot_position(3, 0, 0);
    call::util_init_six_slots();
    call::player_init_table();
    call::effect_init_table();
    call::hud_init_display_block();

    store<uint8_t>(0x0C2E46F6, 0);
    for (uint32_t net = 0; net < kNetCount; ++net) {
        const uint32_t object = kNetObjects + kNetObjectSize * net;
        store<uint32_t>(kNetPointers + 4 * net, object);
        call::anim_slot_start(object, net);
    }
    call::effect_record_init();
    store<uint32_t>(state() + 76, 0);
    call::match_set_phase(kStartPhase);

    store<int32_t>(0x0C2E46F8, 1);
    store<int32_t>(0x0C2E46FC, kUnsetSide);
    store<int32_t>(0x0C2E4700, kUnsetSide);
    store<int32_t>(0x0C2DCF1C, 1);
    store<int32_t>(0x0C2DCF20, 0);
    store<uint8_t>(0x0C29DD1D, 0);
    store<uint8_t>(0x0C29DD1C, 0);
    store<uint8_t>(0x0C29DD1E, 2);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A4ACC, match_init, game::match::init_match)
