// game_main_init: the game's initialisation chain, from the hardware set-up to the first menu screen.
//
// The original keeps a few values in callee-saved registers (r8..r13) across its calls, and some of its callees
// record those registers: task creation saves a setjmp context of whatever the callers hold. So this rewrite holds
// the same values in the same registers at every call (and restores the caller's on return, as the original's pops
// do), and runs its calls at the original's stack depth.
#include "abi.h"

namespace vs2::game::engine {
namespace {

// Called functions.
constexpr uint32_t kSysHardwareInit = 0x0C04993C;
constexpr uint32_t kSdkHeapInit = 0x0C049594;
constexpr uint32_t kGdMapErrorCode = 0x0C12249C;
constexpr uint32_t kGfxInitMode = 0x0C025F80;
constexpr uint32_t kEngineBootInitStage = 0x0C04997A;
constexpr uint32_t kIrqStoreVbrTableBase = 0x0C0223C8;
constexpr uint32_t kGfxSetLatencyDefault = 0x0C026330;
constexpr uint32_t kGfxSetLatencyMode = 0x0C0263F0;
constexpr uint32_t kGfxSetCtxPtr = 0x0C026320;
constexpr uint32_t kGfxSetPvrUncachedAddress = 0x0C0264C0;
constexpr uint32_t kGfxViewportSetup = 0x0C0266A0;
constexpr uint32_t kGfxBuildLut = 0x0C02B500;
constexpr uint32_t kMemPoolInit = 0x0C024E80;
constexpr uint32_t kTexPoolInit = 0x0C024FD0;
constexpr uint32_t kGfxInitBitmap = 0x0C02BEE0;
constexpr uint32_t kTexEntryTableInit = 0x0C025630;
constexpr uint32_t kTexSetAllocContext = 0x0C0258D0;
constexpr uint32_t kGfxSetMode = 0x0C114E72;
constexpr uint32_t kGfxInitSlots = 0x0C0281C0;
constexpr uint32_t kGfxSetMultiRecordModeWord = 0x0C0281F0;
constexpr uint32_t kGfxSetTablePtr = 0x0C027AA0;
constexpr uint32_t kGfxInitTables = 0x0C027AE0;
constexpr uint32_t kGfxEnableFlag1 = 0x0C027E20;
constexpr uint32_t kGfxSetFlagCtrl = 0x0C027B80;
constexpr uint32_t kGfxInitSurfaces = 0x0C028B50;
constexpr uint32_t kGfxSetClearColor = 0x0C026020;
constexpr uint32_t kGfxApplyDefaultState = 0x0C025C90;
constexpr uint32_t kTexPoolReset = 0x0C025070;
constexpr uint32_t kMapleTablesResetMasked = 0x0C1232C0;
constexpr uint32_t kTaskResetTimers = 0x0C122430;
constexpr uint32_t kSysSetCacheModeUncached = 0xAC02250C;          // called through the P2 mirror
constexpr uint32_t kSysCacheInvalidateArraysUncached = 0xAC0225B4;
constexpr uint32_t kGfxFlushFrame = 0x0C025980;
constexpr uint32_t kGdFsInitThunk = 0x0C020786;
constexpr uint32_t kGdDevCall20Thunk = 0x0C021538;
constexpr uint32_t kAssetLoadTable = 0x0C122F40;
constexpr uint32_t kSoundSystemInit = 0x0C1242D8;
constexpr uint32_t kOptionSetHandle = 0x0C023D04;
constexpr uint32_t kOptionReadFlag7E = 0x0C023D56;
constexpr uint32_t kSndSendVoiceSet = 0x0C12436C;
constexpr uint32_t kSndChannelLoadSound = 0x0C1246BC;
constexpr uint32_t kSndSetRingBase = 0x0C125202;
constexpr uint32_t kGfxInitModes = 0x0C02BD50;
constexpr uint32_t kGfxUseSecondModifier = 0x0C026BA0;
constexpr uint32_t kGfxSetDrawSourceModeBits = 0x0C02BD80;
constexpr uint32_t kGfxSetDrawEmitSign = 0x0C02BDB0;
constexpr uint32_t kGfxConfigureRenderHook = 0x0C026BF0;
constexpr uint32_t kRtcInit = 0x0C0237A4;
constexpr uint32_t kVmuCardSlotsInit = 0x0C121F58;
constexpr uint32_t kMatchResetVars = 0x0C11904C;
constexpr uint32_t kMatchResetGameState = 0x0C10AA64;
constexpr uint32_t kMatchVmuSelectScreen = 0x0C10AABC;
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
    call_game(kSysHardwareInit);
    const uint32_t heapStart = load<uint32_t>(kHeapStart);
    call_game(kSdkHeapInit, heapStart, load<uint32_t>(kHeapEnd) - heapStart);
    const uint32_t mode = call_game<uint32_t>(kGdMapErrorCode, load<uint32_t>(local0));
    call_game(kGfxInitMode, mode, 128u, 1u);
    set_interrupt_mask(14);
    call_game(kEngineBootInitStage);
    call_game(kIrqStoreVbrTableBase);
    set_interrupt_mask(0);
    call_game(kGfxSetLatencyDefault);
    call_game(kGfxSetLatencyMode, 0u);
    call_game(kGfxSetCtxPtr, 0x00100000u);
    call_game(kGfxSetPvrUncachedAddress, load<uint32_t>(kPvrUncachedAddress));
    call_game(kGfxViewportSetup, 0u, 0x00033450u, 0x0004C6CEu, 1250u);
    call_game(kGfxBuildLut);
    call_game(kMemPoolInit, kMemPool, kMemPoolEnd);
    cpu.r[13] = kBitmapSize;
    call_game(kTexPoolInit, kTexPool, kBitmapSize, kBitmapSize);
    call_game(kGfxInitBitmap, kBitmap, kBitmapSize, kBitmapSize);
    call_game(kTexEntryTableInit, kTexEntryTable, 64u);
    call_game(kTexSetAllocContext, 1u);
    call_game(kGfxSetMode, 2u);
    call_game(kGfxInitSlots);
    call_game(kGfxSetMultiRecordModeWord, 0u);
    call_game(kGfxSetTablePtr, kGfxTable);
    call_game(kGfxInitTables);
    call_game(kGfxEnableFlag1);
    call_game(kGfxSetFlagCtrl, 1u);
    call_game(kGfxInitSurfaces, kSurfaces, 64u);
    call_game(kGfxSetClearColor, 0u);
    call_game(kGfxApplyDefaultState, 0u, 0u, 0u);
    call_game(kTexPoolReset);
    call_game(kMapleTablesResetMasked, 2u);
    call_game(kTaskResetTimers);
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
        call_game(kGfxFlushFrame);
        set_interrupt_mask(15);
        cpu.r[13] = call_game<uint32_t>(kGdFsInitThunk, kFsInitArgument, kFsWorkArea & kAlign32, kFsMaxFiles,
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
        call_game(kGfxFlushFrame);
        cpu.r[13] = call_game<uint32_t>(kGdDevCall20Thunk, kDriveCommand);
        if (cpu.r[13] == 0) break;
        cpu.r[10] += 1;
    }

    call_game(kSysSetCacheModeUncached, kCacheModeOn);
    call_game(kAssetLoadTable, kAssetNameTable, kAssetCount, load<uint32_t>(kAssetLoadArgument));
    call_game(kSoundSystemInit, kSoundChannels + 64, kSoundDriver, kSoundBuffer, kSoundChannels);
    if (call_game<uint32_t>(kOptionSetHandle, kOptionHandle) != 0) fatal(0x0C10D82A, kAfterOptionSetHandle, 1);
    const uint32_t readFailed = call_game<uint32_t>(kOptionReadFlag7E, local4);
    if (readFailed == 0 && load<uint32_t>(local4) == 1) {
        call_game(kSndSendVoiceSet, 1u);
        store<uint8_t>(kVoiceOff, 0);
    } else {
        call_game(kSndSendVoiceSet, 0u);
        store<uint8_t>(kVoiceOff, 1);
    }
    call_game(kSndChannelLoadSound, 502u, 0u, 8u);
    call_game(kSndSetRingBase, 289u);
    call_game(kGfxInitModes, 128u);
    call_game(kGfxUseSecondModifier);
    call_game(kGfxSetDrawSourceModeBits, 1u);
    call_game(kGfxSetDrawEmitSign, 1u);
    call_game(kGfxConfigureRenderHook, 10u, 10u);
    call_game(kRtcInit);
    call_game_returning_to(0x0C10D898, kVmuCardSlotsInit);  // its tasks record the return address
    call_game(kMatchResetVars, 1u);
    call_game(kMatchResetGameState);
    call_game(kMatchVmuSelectScreen, 0u, 0u, 0u);
    for (int i = 0; i < 6; ++i) cpu.r[8 + i] = saved[i];
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D560, game_main_init, game::engine::game_main_init)
