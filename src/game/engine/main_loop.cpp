// The game's entry: initialisation, then the frame loop (game_main_loop, 0C10CFB0).
//
// It never returns, so it is bound at register level with the NeverReturns result (abi.h): the differential checker
// cannot replay it and the oracle run covers it. The original keeps the game context in r14 for the whole run (its
// callees read it as their current object) and holds several callee addresses in r8..r13; those registers are set
// here the same way, since callees preserve them and may read them.
#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "match/functions.h"
#include "sound/functions.h"

namespace vs2::game::engine {
namespace {

// The game context (r14 of every game function) and the fields the start-up sets.
constexpr uint32_t kGameContext = 0x0C32033C;
constexpr uint32_t kContextDirectionRoutine = 0;    // the direction routine (math_atan2_fixed)
constexpr uint32_t kContextScreenRecord = 52;       // record whose halfwords +4/+10/+16 configure the VMU screen
constexpr uint32_t kContextWorkArea = 56;           // pointer to the work area at context + 0x24DE4
constexpr uint32_t kContextBlockTable = 196;        // 26 pointers to 4 KB blocks at context + 44516
constexpr uint32_t kWorkAreaOffset = 0x24DE4;
constexpr uint32_t kFirstBlockOffset = 44516;
constexpr uint32_t kBlockCount = 26;
constexpr uint32_t kBlockBytes = 4096;

constexpr uint32_t kScreenRecord = 0x0C285C54;
constexpr uint32_t kInitArgument = 0x0C10D1DE;      // passed to game_main_init in r4 (it reads only r6)
constexpr uint32_t kModelTable = 0x0C302CCC;        // u32 model address per model index (gfx_state_init)
constexpr uint32_t kSceneRecord = 0x0C2D8198;       // +248/+252 words, +280 halfword: animation hold
constexpr uint32_t kFrameCounter = 0x0C2CB0E8;      // incremented once per frame (also the random seed)

// Called functions, by address.
constexpr uint32_t kMathAtan2Fixed = 0x0C05ABE0;
constexpr uint32_t kGfxFlushAndFinish = 0x0C1259A0;
constexpr uint32_t kRefreshPortSummaries = 0x0C1232F2;
// The frame.
constexpr uint32_t kTaWriteHeaderWord = 0x0C026150;
constexpr uint32_t kDrawSpriteLayers = 0x0C122C7E;
constexpr uint32_t kGfxFlushAndResetTimer = 0x0C122468;
constexpr uint32_t kSoundLogDump = 0x0C1243F4;
constexpr uint32_t kSoundCommandTick = 0x0C124672;

constexpr uint32_t kAllLists = 15;                  // the TA list mask of every list

// The start-up before the frame loop runs: context fields, game_main_init, and the block table. The original runs
// this part with its return address pushed (4 bytes of stack).
void start_up(Sh4Ctx& cpu) {
    GuestFrame savedReturn(4);
    store<uint32_t>(savedReturn[0], cpu.pr);
    cpu.r[14] = kGameContext;
    store<uint32_t>(kGameContext + kContextScreenRecord, kScreenRecord);
    store<uint32_t>(kGameContext + kContextWorkArea, kGameContext + kWorkAreaOffset);
    store<uint32_t>(kGameContext + kContextDirectionRoutine, kMathAtan2Fixed);
    call::game_main_init(kInitArgument, 0u, 0u);

    store<uint32_t>(kGameContext + kContextScreenRecord, kScreenRecord);
    for (uint32_t block = 0;;) {
        store<uint32_t>(kGameContext + kContextBlockTable + 4 * block,
                        kGameContext + kFirstBlockOffset + kBlockBytes * block);
        if (++block == kBlockCount) break;
        loop_back_edge(0x0C10CFDA);
    }
}

// Loads the game's assets and initialises every subsystem, from the 28-byte frame the loop keeps (`frame`).
void initialise_subsystems(Sh4Ctx& cpu, const GuestFrame& frame) {
    call::game_init_work_globals();
    call::game_load_assets();
    call::hud_load_assets();
    call::util_build_object_table();
    call::init_slot_table();
    call::game_init_asset_sprite_tables();
    call::gd_error_to_status();
    call::gfx_state_init(kModelTable);
    call::asset_load_lang_pack();
    call::match_init();
    call::replay_init_buffers();
    call::screen_fade_reset();
    call::game_main_loop_early_hook_noop();
    cpu.r[13] = kGfxFlushAndFinish;
    for (int i = 0; i < 3; ++i) call::gfx_flush_and_finish();
    cpu.r[12] = kRefreshPortSummaries;
    call::maple_refresh_port_summaries();
    call::game_init_devices();

    store<int32_t>(kSceneRecord + 248, -1);
    store<int32_t>(kSceneRecord + 252, -1);
    store<int16_t>(kSceneRecord + 280, 0);

    // A vector {0, 1, 1, 1} at frame + 12, with pointers to its last three elements at frame + 8, + 0 and + 4.
    const uint32_t vector = frame[12];
    store<float>(vector, 0.0f);
    store<uint32_t>(frame[8], vector + 4);
    store<uint32_t>(frame[0], vector + 8);
    store<uint32_t>(frame[4], vector + 12);
    store<float>(vector + 12, 1.0f);
    store<float>(vector + 8, 1.0f);
    store<float>(vector + 4, 1.0f);
    call::gfx_store_vec4(0u, vector);
    call::gfx_store_vec3_and_copy(load<float>(load<uint32_t>(frame[8])), load<float>(load<uint32_t>(frame[0])),
              load<float>(load<uint32_t>(frame[4])));
    call::gfx_set_entry_flag(0u, 2u);
    call::gfx_set_slot_mask(0u, 1u);
}

// One frame: input, game state, stadium, rendering and sound, in the original's order.
void run_frame(Sh4Ctx& cpu) {
    call::timer_sample();
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    const uint32_t screen = load<uint32_t>(kGameContext + kContextScreenRecord);
    cpu.r[13] = screen;
    call::match_vmu_select_screen(static_cast<int32_t>(load<int16_t>(screen + 4)),
              static_cast<int32_t>(load<int16_t>(screen + 10)), static_cast<int32_t>(load<int16_t>(screen + 16)));
    call::gfx_reset_model_matrix_thunk();
    call::mem_pool_reset();
    call_game(kTaWriteHeaderWord, kAllLists, 0u);
    {
        GuestFrame stackArgument(4);   // the fifth argument
        store<uint32_t>(stackArgument[0], kAllLists);
        call::ta_flush_lists_by_mask(0u, 0u, 20u, kAllLists);
    }
    call::pad_merge_port_states();
    call::match_state_dispatch();
    call::screen_fade_step();
    call::game_main_loop_late_hook_noop();
    call::match_update_stadium_objects();
    call::gfx_flush_dirty_state_and_scale();
    call::vibration_frame_step();
    call::pad_ctrl_step();
    call::sprite_layer_draw_all();
    call::maple_refresh_port_summaries();
    call::gfx_flush_and_reset_timer();
    call::snd_log_ring_dump();
    call::snd_command_frame_tick();
}

NeverReturns main_loop(Sh4Ctx& cpu) {
    start_up(cpu);
    GuestFrame frame(28);
    initialise_subsystems(cpu, frame);
    // The original keeps the frame's callees in r8..r11 from here on.
    cpu.r[10] = kSoundLogDump;
    cpu.r[11] = kDrawSpriteLayers;
    cpu.r[8] = kGfxFlushAndResetTimer;
    cpu.r[9] = kSoundCommandTick;
    for (;;) {
        run_frame(cpu);
        loop_back_edge(0x0C10D0BE);
    }
}

}  // namespace
}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10CFB0, game_main_loop, game::engine::main_loop)
