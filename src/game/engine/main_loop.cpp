// The game's entry: initialisation, then the frame loop (game_main_loop, 0C10CFB0).
//
// It never returns, so it is bound at register level with the NeverReturns result (abi.h): the differential checker
// cannot replay it and the oracle run covers it. The original keeps the game context in r14 for the whole run (its
// callees read it as their current object) and holds several callee addresses in r8..r13; those registers are set
// here the same way, since callees preserve them and may read them.
#include "abi.h"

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
constexpr uint32_t kGameMainInit = 0x0C10D560;
constexpr uint32_t kGameInitWorkGlobals = 0x0C10D218;
constexpr uint32_t kGameLoadAssets = 0x0C10D424;
constexpr uint32_t kHudLoadAssets = 0x0C1166B8;
constexpr uint32_t kBuildObjectTable = 0x0C0A4984;
constexpr uint32_t kInitSlotTable = 0x0C10A8DC;
constexpr uint32_t kInitAssetSpriteTables = 0x0C10D370;
constexpr uint32_t kGdErrorToStatus = 0x0C1224E4;
constexpr uint32_t kGfxStateInit = 0x0C1142D8;
constexpr uint32_t kLoadLanguagePack = 0x0C0ED594;
constexpr uint32_t kMatchInit = 0x0C0A4ACC;
constexpr uint32_t kReplayInitBuffers = 0x0C0CDA28;
constexpr uint32_t kScreenFadeReset = 0x0C08F618;
constexpr uint32_t kStartupHook = 0x0C076558;       // empty in this build
constexpr uint32_t kGfxFlushAndFinish = 0x0C1259A0;
constexpr uint32_t kRefreshPortSummaries = 0x0C1232F2;
constexpr uint32_t kInitDevices = 0x0C10DA58;
constexpr uint32_t kGfxStoreVec4 = 0x0C0283D0;
constexpr uint32_t kGfxStoreVec3AndCopy = 0x0C02B790;
constexpr uint32_t kGfxSetEntryFlag = 0x0C028360;
constexpr uint32_t kGfxSetSlotMask = 0x0C0284B0;
// The frame.
constexpr uint32_t kTimerSample = 0x0C026A30;
constexpr uint32_t kVmuSelectScreen = 0x0C10AABC;
constexpr uint32_t kResetModelMatrix = 0x0C1144D2;
constexpr uint32_t kMemPoolReset = 0x0C024EC0;
constexpr uint32_t kTaWriteHeaderWord = 0x0C026150;
constexpr uint32_t kTaFlushListsByMask = 0x0C0260D0;
constexpr uint32_t kPadMergePortStates = 0x0C115020;
constexpr uint32_t kMatchStateDispatch = 0x0C0A4C50;
constexpr uint32_t kScreenFadeStep = 0x0C09005A;
constexpr uint32_t kFrameHook = 0x0C0765C6;         // empty in this build
constexpr uint32_t kUpdateStadiumObjects = 0x0C0BE244;
constexpr uint32_t kGfxFlushDirtyState = 0x0C1144D6;
constexpr uint32_t kVibrationFrameStep = 0x0C116CFE;
constexpr uint32_t kPadControlStep = 0x0C113B00;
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
    call_game(kGameMainInit, kInitArgument, 0u, 0u);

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
    call_game(kGameInitWorkGlobals);
    call_game(kGameLoadAssets);
    call_game(kHudLoadAssets);
    call_game(kBuildObjectTable);
    call_game(kInitSlotTable);
    call_game(kInitAssetSpriteTables);
    call_game(kGdErrorToStatus);
    call_game(kGfxStateInit, kModelTable);
    call_game(kLoadLanguagePack);
    call_game(kMatchInit);
    call_game(kReplayInitBuffers);
    call_game(kScreenFadeReset);
    call_game(kStartupHook);
    cpu.r[13] = kGfxFlushAndFinish;
    for (int i = 0; i < 3; ++i) call_game(kGfxFlushAndFinish);
    cpu.r[12] = kRefreshPortSummaries;
    call_game(kRefreshPortSummaries);
    call_game(kInitDevices);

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
    call_game(kGfxStoreVec4, 0u, vector);
    call_game(kGfxStoreVec3AndCopy, load<float>(load<uint32_t>(frame[8])), load<float>(load<uint32_t>(frame[0])),
              load<float>(load<uint32_t>(frame[4])));
    call_game(kGfxSetEntryFlag, 0u, 2u);
    call_game(kGfxSetSlotMask, 0u, 1u);
}

// One frame: input, game state, stadium, rendering and sound, in the original's order.
void run_frame(Sh4Ctx& cpu) {
    call_game(kTimerSample);
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    const uint32_t screen = load<uint32_t>(kGameContext + kContextScreenRecord);
    cpu.r[13] = screen;
    call_game(kVmuSelectScreen, static_cast<int32_t>(load<int16_t>(screen + 4)),
              static_cast<int32_t>(load<int16_t>(screen + 10)), static_cast<int32_t>(load<int16_t>(screen + 16)));
    call_game(kResetModelMatrix);
    call_game(kMemPoolReset);
    call_game(kTaWriteHeaderWord, kAllLists, 0u);
    {
        GuestFrame stackArgument(4);   // the fifth argument
        store<uint32_t>(stackArgument[0], kAllLists);
        call_game(kTaFlushListsByMask, 0u, 0u, 20u, kAllLists);
    }
    call_game(kPadMergePortStates);
    call_game(kMatchStateDispatch);
    call_game(kScreenFadeStep);
    call_game(kFrameHook);
    call_game(kUpdateStadiumObjects);
    call_game(kGfxFlushDirtyState);
    call_game(kVibrationFrameStep);
    call_game(kPadControlStep);
    call_game(kDrawSpriteLayers);
    call_game(kRefreshPortSummaries);
    call_game(kGfxFlushAndResetTimer);
    call_game(kSoundLogDump);
    call_game(kSoundCommandTick);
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
