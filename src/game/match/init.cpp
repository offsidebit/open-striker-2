// match_init: the one-time set-up of a match - validates the save block,
// points the controller at its state blocks, seeds the random generator,
// initialises the slot, player, effect and net tables, enters phase 4 and
// sets the scoring globals to their defaults. The globals' meanings are named
// only where other rewrites established them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

void init_match(ContextPointer context) {
    constexpr uint32_t kValidateSave = 0x0C0768EE;      // save_validate_block()
    constexpr uint32_t kNoop07F8E4 = 0x0C07F8E4;        // match_init_hook_noop()
    constexpr uint32_t kInitStateBlock = 0x0C0ABC8A;    // match_init_state_block()
    constexpr uint32_t kReadSeed = 0x0C10CED4;          // hud_read_clock_word(&seed)
    constexpr uint32_t kSeedRandom = 0x0C10A964;        // rand_seed_mul(seed)
    constexpr uint32_t kNoop116C44 = 0x0C116C44;        // scene_fade_hook_noop(a, b, c)
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;   // gfx_set_slot_position(slot, x, y)
    constexpr uint32_t kInitSixSlots = 0x0C0EC0FC;      // util_init_six_slots()
    constexpr uint32_t kInitPlayers = 0x0C0926A4;       // player_init_table()
    constexpr uint32_t kInitEffects = 0x0C09273A;       // effect_init_table()
    constexpr uint32_t kInit092F58 = 0x0C092F58;        // hud_init_display_block()
    constexpr uint32_t kStartAnimSlot = 0x0C0CB000;     // anim_slot_start(object, index)
    constexpr uint32_t kInitEffectRecord = 0x0C0CBE74;  // effect_record_init()
    constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(phase)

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
    call_game(kValidateSave);
    call_game(kNoop07F8E4);

    store<uint32_t>(context.address + kBlockPointer, context.address + kSecondBlock);
    store<uint32_t>(load<uint32_t>(context.address + kBlockPointer), 0);
    const uint32_t flag = context.address + kSecondBlock + 4;
    store<uint32_t>(context.address + kFlagPointer, flag);
    store<uint32_t>(flag, 1);
    store<uint32_t>(context.address + kRecordPointer, context.address + kRecordBlock);
    call_game(kInitStateBlock);

    store<int32_t>(0x0C25B758, kFirstCountdown);
    call_game(kReadSeed, frame[0]);
    call_game(kSeedRandom, load<uint32_t>(frame[0]));
    call_game(kNoop116C44, kNoopA, kNoopB, 0u);
    call_game(kSetSlotPosition, 2, 0, 0);
    call_game(kSetSlotPosition, 3, 0, 0);
    call_game(kInitSixSlots);
    call_game(kInitPlayers);
    call_game(kInitEffects);
    call_game(kInit092F58);

    store<uint8_t>(0x0C2E46F6, 0);
    for (uint32_t net = 0; net < kNetCount; ++net) {
        const uint32_t object = kNetObjects + kNetObjectSize * net;
        store<uint32_t>(kNetPointers + 4 * net, object);
        call_game(kStartAnimSlot, object, net);
    }
    call_game(kInitEffectRecord);
    store<uint32_t>(state() + 76, 0);
    call_game(kSetPhase, kStartPhase);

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
