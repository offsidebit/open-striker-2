// game_main_init: the game's initialisation chain, from the hardware set-up to the first menu screen.
//
// The original keeps a few values in callee-saved registers (r8..r13) across its calls, and some of its callees
// record those registers: task creation saves a setjmp context of whatever the callers hold. So this rewrite holds
// the same values in the same registers at every call (and restores the caller's on return, as the original's pops
// do), and runs its calls at the original's stack depth.
#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "input/functions.h"
#include "match/functions.h"
#include "save/functions.h"
#include "sound/functions.h"

namespace vs2::game::engine {
namespace {

// Called functions.
constexpr uint32_t kGfxApplyDefaultState = 0x0C025C90;
constexpr uint32_t kSysSetCacheModeUncached = 0xAC02250C;          // called through the P2 mirror
constexpr uint32_t kSysCacheInvalidateArraysUncached = 0xAC0225B4;
constexpr uint32_t kGfxFlushFrame = 0x0C025980;
constexpr uint32_t kGdDevCall20Thunk = 0x0C021538;
constexpr uint32_t kVmuCardSlotsInit = 0x0C121F58;
constexpr uint32_t kFatalError = 0x0C10D9EC;   // fatal_error(return address, line): reports and stops

// Data.
constexpr uint32_t kHeapEnd = 0x0C1AA8BC;
constexpr uint32_t kHeapStart = 0x0C1AA8B8;
constexpr uint32_t kPvrUncachedAddress = 0x0C1AA8CC;
constexpr uint32_t kMemPool = 0x0C1C1EC0;
constexpr uint32_t kMemPoolEnd = 0x0C1F4B40;
constexpr uint32_t kTexPool = 0x0C36454C;
constexpr uint32_t kBitmap = 0x0C36F960;
constexpr uint32_t kBitmapSize = 672;
constexpr uint32_t kTexEntryTable = 0x0C2C003C;
constexpr uint32_t kGfxTable = 0x0C1259C0;
constexpr uint32_t kSurfaces = 0x0C31F2F4;
constexpr uint32_t kDriveBuffer = 0x0C2C1DE7;   // aligned down to 32 bytes
constexpr uint32_t kFsWorkArea = 0x0C2C0533;    // aligned down to 32 bytes
constexpr uint32_t kAlign32 = 0xFFFFFFE0;
constexpr uint32_t kFsMaxFiles = 800;
constexpr uint32_t kFsInitArgument = 16;
constexpr uint32_t kDriveCommand = 0x0C17E2EC;
constexpr uint32_t kDriveAttempts = 5;
constexpr uint32_t kAssetNameTable = 0x0C19F5F0;
constexpr uint32_t kAssetCount = 705;
constexpr uint32_t kAssetLoadArgument = 0x0C1AA8C0;
constexpr uint32_t kSoundChannels = 453;
constexpr uint32_t kSoundDriver = 0x0C19EDDC;
constexpr uint32_t kSoundBuffer = 0x0C2CA8B8;
constexpr uint32_t kOptionHandle = 0x0C35DEEC;
constexpr uint32_t kVoiceOff = 0x0C2D82B4;      // byte: 1 when the voice set is off
constexpr uint32_t kCacheModeOff = 0;
constexpr uint32_t kCacheModeOn = 261;
constexpr uint32_t kAllCacheArrays = 63;

// Return addresses of the original's calls that reach fatal_error (it reports the caller's pr).
constexpr uint32_t kAfterFsInit = 0x0C10D778, kAfterDriveCall = 0x0C10D7D4, kAfterOptionSetHandle = 0x0C10D81C;

void fatal(uint32_t returnAddress, uint32_t reportedPr, uint32_t line) {
    call_game_returning_to(returnAddress, kFatalError, reportedPr, line);
}

}  // namespace

void game_main_init(uint32_t, uint32_t, uint32_t errorArgument) {
    Sh4Ctx& cpu = g_cpu;
    uint32_t saved[6];
    for (int i = 0; i < 6; ++i) saved[i] = cpu.r[8 + i];
    GuestFrame frame(36);  // r13..r8, pr, then two locals
    for (int reg = 13; reg >= 8; --reg) store<uint32_t>(frame[8 + 4 * (reg - 7)], cpu.r[reg]);
    store<uint32_t>(frame[8], cpu.pr);
    const uint32_t local0 = frame[0], local4 = frame[4];
    store<uint32_t>(local0, errorArgument);

    set_interrupt_mask(14);
    call::sys_hardware_init();
    const uint32_t heapStart = load<uint32_t>(kHeapStart);
    call::sdk_heap_init(heapStart, load<uint32_t>(kHeapEnd) - heapStart);
    const uint32_t mode = call::gd_map_error_code(load<uint32_t>(local0));
    call::gfx_init_mode(mode, 128u, 1u);
    set_interrupt_mask(14);
    call::engine_boot_init_stage();
    call::irq_store_vbr_table_base();
    set_interrupt_mask(0);
    call::gfx_set_latency_default();
    call::gfx_set_latency_mode(0u);
    call::gfx_set_ctx_ptr(0x00100000u);
    call::gfx_set_pvr_uncached_address(load<uint32_t>(kPvrUncachedAddress));
    call::gfx_viewport_setup(0u, 0x00033450u, 0x0004C6CEu, 1250u);
    call::gfx_build_lut();
    call::mem_pool_init(kMemPool, kMemPoolEnd);
    cpu.r[13] = kBitmapSize;
    call::tex_pool_init(kTexPool, kBitmapSize, kBitmapSize);
    call::gfx_init_bitmap(kBitmap, kBitmapSize, kBitmapSize);
    call::tex_entry_table_init(kTexEntryTable, 64u);
    call::tex_set_alloc_context(1u);
    call::gfx_set_mode(2u);
    call::gfx_init_slots();
    call::gfx_set_multi_record_mode_word(0u);
    call::gfx_set_table_ptr(kGfxTable);
    call::gfx_init_tables();
    call::gfx_enable_flag_1();
    call::gfx_set_flag_ctrl(1u);
    call::gfx_init_surfaces(kSurfaces, 64u);
    call::gfx_set_clear_color(0u);
    call_game(kGfxApplyDefaultState, 0u, 0u, 0u);
    call::tex_pool_reset();
    call::maple_tables_reset_masked(2u);
    call::task_reset_timers();
    call_game(kSysSetCacheModeUncached, kCacheModeOff);
    call_game(kSysCacheInvalidateArraysUncached, kAllCacheArrays);
    set_interrupt_mask(0);

    // Initialise the file system (up to five attempts, each after a frame).
    cpu.r[10] = kAlign32;
    cpu.r[8] = kFsMaxFiles;
    cpu.r[9] = 0;
    cpu.r[11] = kGfxFlushFrame;
    store<uint32_t>(local0, kDriveBuffer & kAlign32);
    cpu.r[12] = kDriveAttempts;
    for (;;) {
        if (static_cast<int32_t>(cpu.r[9]) >= static_cast<int32_t>(cpu.r[12])) {
            if (cpu.r[13] != 0) fatal(0x0C10D79A, kAfterFsInit, 47);
            break;
        }
        loop_back_edge(0x0C10D75C);
        call::gfx_flush_frame();
        set_interrupt_mask(15);
        cpu.r[13] = call::gd_fs_init_thunk(kFsInitArgument, kFsWorkArea & kAlign32, kFsMaxFiles,
                                        load<uint32_t>(local0));
        set_interrupt_mask(0);
        if (cpu.r[13] == 0) break;
        cpu.r[9] += 1;
    }
    // Then the drive (up to five attempts as well).
    cpu.r[9] = kGdDevCall20Thunk;
    cpu.r[8] = kDriveCommand;
    cpu.r[10] = 0;
    for (;;) {
        if (static_cast<int32_t>(cpu.r[10]) >= static_cast<int32_t>(cpu.r[12])) {
            if (cpu.r[13] != 0) fatal(0x0C10D7EE, kAfterDriveCall, 50);
            break;
        }
        loop_back_edge(0x0C10D7CC);
        call::gfx_flush_frame();
        cpu.r[13] = call_game<uint32_t>(kGdDevCall20Thunk, kDriveCommand);
        if (cpu.r[13] == 0) break;
        cpu.r[10] += 1;
    }

    call_game(kSysSetCacheModeUncached, kCacheModeOn);
    call::asset_load_table(kAssetNameTable, kAssetCount, load<uint32_t>(kAssetLoadArgument));
    call::sound_system_init(kSoundChannels + 64, kSoundDriver, kSoundBuffer, kSoundChannels);
    if (static_cast<uint32_t>(call::option_set_handle(kOptionHandle)) != 0) fatal(0x0C10D82A, kAfterOptionSetHandle, 1);
    const uint32_t readFailed = static_cast<uint32_t>(call::option_read_flag_7e(local4));
    if (readFailed == 0 && load<uint32_t>(local4) == 1) {
        call::snd_send_voice_set(1u);
        store<uint8_t>(kVoiceOff, 0);
    } else {
        call::snd_send_voice_set(0u);
        store<uint8_t>(kVoiceOff, 1);
    }
    call::snd_channel_load_sound(502u, 0u, 8u);
    call::snd_set_ring_base(289u);
    call::gfx_init_modes(128u);
    call::gfx_use_second_modifier();
    call::gfx_set_draw_source_mode_bits(1u);
    call::gfx_set_draw_emit_sign(1u);
    call::gfx_configure_render_hook(10u, 10u);
    call::rtc_init();
    call_game_returning_to(0x0C10D898, kVmuCardSlotsInit);  // its tasks record the return address
    call::match_reset_vars(1u);
    call::match_reset_game_state();
    call::match_vmu_select_screen(0u, 0u, 0u);
    for (int i = 0; i < 6; ++i) cpu.r[8 + i] = saved[i];
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D560, game_main_init, game::engine::game_main_init)
