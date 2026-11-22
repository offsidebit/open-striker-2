// Start-up of the Kamui graphics library (libninja): its configuration lookup, the default state block, the PowerVR
// core registers, the DMA controller, the tile accelerator and fog, and the sequence that runs them all.
#include "abi.h"
#include "guest.h"
#include "registers.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kUncached = 0xA0000000;              // P2 alias of a physical address
constexpr uint32_t kPvrWriteRegister = 0x0C058AC4;      // pvr_write_reg(offset from the PVR's ID register, value)
constexpr uint32_t kPvrWriteRegisterThunk = 0x0C0578EC; // pvr_write_reg_thunk(offset, value)
constexpr uint32_t kPvrReadRegister = 0x0C058AF6;       // pvr_read_reg(offset) -> value
constexpr uint32_t kConfigValue = 0x0C057520;           // kamui_config_lookup(section, key, default)
constexpr uint32_t kCopyWords = 0x0C058A3E;             // sq_copy_words(destination, source, bytes)

// Library globals shared by several of the routines below.
constexpr uint32_t kRevisionClass = 0x0C23A65C;   // 5, or 6 for the PVR revisions from 17 (allocation mode)
constexpr uint32_t kLibraryFlags = 0x0C23A660;    // feature bits chosen from the system-bus revision
constexpr uint32_t kIspFeedShadow = 0x0C23A970;   // ISP_FEED_CFG value used in revision class 6
constexpr uint32_t kOptionFlags = 0x0C23A6C4;     // packed list options handed to ta_set_list_options
constexpr uint32_t kListLayout = 0x0C23A6C8;      // per parity: region array, object lists, ISP and TSP parameters

// PVR register offsets (from the ID register at 005F8000).
constexpr uint32_t kSoftReset = reg::kPvrSoftReset - reg::kPvrId;
constexpr uint32_t kSpanSortConfig = 0x30, kFbReadControl = 0x44, kFbWriteControl = 0x48, kFbLineStride = 0x4C;
constexpr uint32_t kFbReadSize = 0x5C, kFbClipX = 0x68, kFbClipY = 0x6C;
constexpr uint32_t kShadowScale = reg::kPvrShadowScale - reg::kPvrId, kCullValue = 0x78, kParamConfig = 0x7C;
constexpr uint32_t kHalfOffset = 0x80, kPerpendicularValue = 0x84, kBackgroundDepth = 0x88;
constexpr uint32_t kBackgroundTag = reg::kPvrIspBackground - reg::kPvrId;
constexpr uint32_t kIspFeedConfig = reg::kPvrIspFeedConfig - reg::kPvrId;
constexpr uint32_t kSdramRefresh = 0xA0, kSdramConfig = 0xA8;
constexpr uint32_t kFogColorRam = reg::kPvrFogColorRam - reg::kPvrId;
constexpr uint32_t kFogColorVertex = reg::kPvrFogColorVertex - reg::kPvrId;
constexpr uint32_t kFogDensity = reg::kPvrFogDensity - reg::kPvrId;
constexpr uint32_t kFogClampMax = 0xBC, kFogClampMin = 0xC0, kTextureControl = 0xE4, kFbBurstControl = 0x110;
constexpr uint32_t kFogTable = reg::kPvrFogTable - reg::kPvrId, kFogTableEntries = 128;

constexpr uint32_t kGrey = 0x007F7F7F;            // the default fog colours

}  // namespace

// kamui_config_lookup: Kamui's configuration lookup, a built-in stand-in for a configuration file: the value of
// `key` in `section`. Only section "HARDWARE" is known; any other section gives `fallback`. In it,
// "EnableTexture16MB" is 0; for any other key the library falls off the end without a return value, so the caller
// gets whatever the string compare left in its first argument register - reproduced here, although no call in this
// game asks for another HARDWARE key (the others ask for KAMUI, RENDER and VertexBuffer keys).
uint32_t kamui_config_lookup(uint32_t section, uint32_t key, uint32_t fallback) {
    constexpr uint32_t kCompareStrings = 0x0C02FCC8;   // util_fill_record_wrap(a, b): strcmp
    constexpr uint32_t kSectionHardware = 0x0C12B628, kKeyEnableTexture16Mb = 0x0C12B634;
    constexpr uint32_t kFrameBytes = 12;               // pr and two spilled arguments
    GuestFrame frame(kFrameBytes);
    if (call_game<int32_t>(kCompareStrings, section, kSectionHardware) != 0) return fallback;
    if (call_game<int32_t>(kCompareStrings, key, kKeyEnableTexture16Mb) != 0) {
        return g_cpu.r[4];   // the compare's leftover first-argument register (the library's missing return)
    }
    return 0;
}

// kamui_prepare_state: fills Kamui's state with its defaults before the hardware is set up. The 1268-byte state
// block (0C23A658, its address kept at 0C18B0C8) is cleared the first time; its first word points to the five-word
// record at 0C23AB4C (3, 2, 6, 0, 0C18AE58; meaning not established). Then: the display-mode heights (496, 512, 528, 544, 560), the interrupt vector table
// (engine_vector_table_init), render and list state cleared, the V-sync divider from RENDER/VSYNCCount, texture
// memory 8 MB, strip length 3, the TA defaults (ta_init_default_state), and the parameter memory layout from the
// RENDER sizes (RegionSize, ObjListSize, ISPParamSize, TSPParamSize, each rounded down to 2 KB): for both buffer
// parities, 4 MB apart, the start of each area and the room left below 0x7D0000. Last come the frame slots, the
// vertex buffer (VertexBuffer/BufferBase, BufferSize), TA status pooling, the three time-outs and the list options
// (15).
void kamui_prepare_state() {
    constexpr uint32_t kStatePointer = 0x0C18B0C8, kStateBlock = 0x0C23A658, kStateBytes = 1268;
    constexpr uint32_t kMemSetBytes = 0x0C03CE68;      // mem_set_bytes(address, value, bytes)
    constexpr uint32_t kDescriptor = 0x0C23AB4C, kDescriptorTable = 0x0C18AE58;
    constexpr uint32_t kHoldBase = 0x0C23A690;         // three words, then two more 28 bytes further
    constexpr uint32_t kModeHeights = 0x0C23AB34, kFirstModeHeight = 496, kModeHeightStep = 16, kModeCount = 5;
    constexpr uint32_t kInitVectorTable = 0x0C049B20;  // engine_vector_table_init()
    constexpr uint32_t kRenderBusy = 0x0C23A864, kListEndPending = 0x0C23A868;
    constexpr uint32_t kVSyncDivider = 0x0C23A840, kVSyncCountdown = 0x0C23A83C;
    constexpr uint32_t kWordA66C = 0x0C23A66C, kTextureMemory = 0x0C23A670, kWordA674 = 0x0C23A674;
    constexpr uint32_t kClipOn = 0x0C23A824, kPresortMode = 0x0C23A820, kWordA81C = 0x0C23A81C;
    constexpr uint32_t kDefaultStripLength = 0x0C23A838, kWordA904 = 0x0C23A904;
    constexpr uint32_t kInitTaDefaults = 0x0C05270C;   // ta_init_default_state()
    constexpr uint32_t kAreaStarts = kListLayout;      // four words per parity
    constexpr uint32_t kRoomLeft = 0x0C23A6E8;         // one word per parity
    constexpr uint32_t kIspAreaBytes = 0x0C23A6F0, kTspAreaBytes = 0x0C23A6F4;
    constexpr uint32_t kParityStride = 0x00400000, kParameterLimit = 0x007D0000, kParities = 2;
    constexpr uint32_t kAreaAlignmentMask = ~0x7FFu;   // the library shifts right and back by 11
    constexpr uint32_t kLayoutLoop = 0x0C05777E;
    constexpr uint32_t kSingleBuffer = 0x0C23A9A0, kDirectList = 0x0C23AA7C, kSlotStates = 0x0C23A9A8;
    constexpr uint32_t kSlotsNone[] = {0x0C23A9AC, 0x0C23A9B0, 0x0C23A9B4};    // set to -1
    constexpr uint32_t kSlotsZero[] = {0x0C23A9B8, 0x0C23A9BC, 0x0C23A9C0};    // filling slot .. current slot
    constexpr uint32_t kWordAA88 = 0x0C23AA88, kSharedHeaderEnabled = 0x0C23AA90, kWordAA8C = 0x0C23AA8C;
    constexpr uint32_t kVertexBufferBase = 0x0C23AA9C, kVertexBufferBytes = 0x0C23AAA0;
    constexpr uint32_t kPoolTaStatus = 0x0C23A6C0;
    constexpr uint32_t kRenderTimeout = 0x0C23A880, kVertexTimeout = 0x0C23A884, kVSyncTimeout = 0x0C23A888;
    constexpr uint32_t kShareModifier = 0x0C23A830, kModifierFromOpaque = 0x0C23A834;
    constexpr uint32_t kDefaultListOptions = 15;
    constexpr uint32_t kOffsetFirst = 0x0C23A874, kOffsetSecond = 0x0C23A878;
    constexpr uint32_t kNoopHook = 0x0C04C0FA;         // util_noop_hook()
    // Configuration keys (section, key, default).
    constexpr uint32_t kRender = 0x0C12B64C, kVertexBuffer = 0x0C12B698;
    constexpr uint32_t kVSyncCount = 0x0C12B654, kRegionSize = 0x0C12B660, kObjListSize = 0x0C12B66C;
    constexpr uint32_t kIspParamSize = 0x0C12B678, kTspParamSize = 0x0C12B688;
    constexpr uint32_t kBufferBase = 0x0C12B6A8, kBufferSize = 0x0C12B6B4, kPoolingTaStatus = 0x0C12B6C0;
    constexpr uint32_t kRenderTimeOut = 0x0C12B6D0, kVertexTimeOut = 0x0C12B6E0, kVSyncTimeOut = 0x0C12B6F0;
    constexpr uint32_t kDefaultRegionSize = 24576, kDefaultObjListSize = 0x0007A000;
    constexpr uint32_t kDefaultParamSize = 0x00180000, kDefaultBufferBase = 0xACC00000;
    constexpr uint32_t kDefaultBufferSize = 0x00400000, kDefaultTimeout = 10;
    constexpr uint32_t kFrameBytes = 44;               // r8-r14, pr and three spilled sizes
    GuestFrame frame(kFrameBytes);
    auto config = [](uint32_t section, uint32_t key, uint32_t fallback) {
        return call_game<uint32_t>(kConfigValue, section, key, fallback);
    };

    if (load<uint32_t>(kStatePointer) == 0) {
        store<uint32_t>(kStatePointer, kStateBlock);
        call_game(kMemSetBytes, load<uint32_t>(kStatePointer), 0u, kStateBytes);
    }
    store<uint32_t>(kDescriptor + 0, 3);
    store<uint32_t>(kDescriptor + 4, 2);
    store<uint32_t>(kDescriptor + 8, 6);
    store<uint32_t>(kDescriptor + 12, 0);
    store<uint32_t>(kDescriptor + 16, kDescriptorTable);
    store<uint32_t>(kStateBlock, kDescriptor);
    for (const uint32_t word : {kHoldBase, kHoldBase + 4, kHoldBase + 8, kHoldBase + 28, kHoldBase + 32}) {
        store<uint32_t>(word, 0);
    }
    for (uint32_t mode = 0; mode < kModeCount; ++mode) {
        store<uint32_t>(kModeHeights + 4 * mode, kFirstModeHeight + kModeHeightStep * mode);
    }
    call_game(kInitVectorTable);
    store<uint32_t>(kRenderBusy, 0);
    store<uint32_t>(kListEndPending, 0);
    store<uint32_t>(kVSyncDivider, config(kRender, kVSyncCount, 1) - 1);
    store<uint32_t>(kVSyncCountdown, load<uint32_t>(kVSyncDivider));
    store<uint32_t>(kWordA66C, 0x00010000);
    store<uint32_t>(kTextureMemory, 0x00800000);
    store<uint32_t>(kWordA674, 0x00800000);
    store<uint32_t>(kClipOn, 0);
    store<uint32_t>(kPresortMode, 0);
    store<uint32_t>(kWordA81C, 0);
    store<uint32_t>(kDefaultStripLength, 3);
    store<uint32_t>(kWordA904, 1);
    call_game(kInitTaDefaults);

    const uint32_t regionBytes = config(kRender, kRegionSize, kDefaultRegionSize) & kAreaAlignmentMask;
    const uint32_t objectListBytes = config(kRender, kObjListSize, kDefaultObjListSize) & kAreaAlignmentMask;
    const uint32_t ispBytes = config(kRender, kIspParamSize, kDefaultParamSize) & kAreaAlignmentMask;
    const uint32_t tspBytes = config(kRender, kTspParamSize, kDefaultParamSize) & kAreaAlignmentMask;
    store<uint32_t>(kIspAreaBytes, ispBytes);
    store<uint32_t>(kTspAreaBytes, tspBytes);
    const uint32_t objectListStart = regionBytes, ispStart = regionBytes + objectListBytes;
    const uint32_t tspStart = ispStart + ispBytes;
    for (uint32_t parity = 0; parity < kParities; ++parity) {
        const uint32_t base = kParityStride * parity, starts = kAreaStarts + 16 * parity;
        store<uint32_t>(starts + 0, base);
        store<uint32_t>(starts + 4, base + objectListStart);
        store<uint32_t>(starts + 8, base + ispStart);
        store<uint32_t>(starts + 12, base + tspStart);
        store<uint32_t>(kRoomLeft + 4 * parity, kParameterLimit - base);
        if (parity + 1 < kParities) loop_back_edge(kLayoutLoop);
    }

    // Frame slots: no single-buffer list, slot states 0, current slots -1, fill counters 0.
    store<uint32_t>(kSingleBuffer, 0);
    store<uint32_t>(kDirectList, 0);
    store<uint32_t>(kSlotStates, 0);
    for (const uint32_t word : kSlotsNone) store<uint32_t>(word, 0xFFFFFFFF);
    for (const uint32_t word : kSlotsZero) store<uint32_t>(word, 0);
    store<uint32_t>(kWordAA88, 0);
    store<uint32_t>(kSharedHeaderEnabled, 0);
    store<uint32_t>(kWordAA8C, 1);
    store<uint32_t>(kVertexBufferBase, config(kVertexBuffer, kBufferBase, kDefaultBufferBase));
    store<uint32_t>(kVertexBufferBytes, config(kVertexBuffer, kBufferSize, kDefaultBufferSize));
    store<uint32_t>(kPoolTaStatus, config(kRender, kPoolingTaStatus, 0));
    store<uint32_t>(kRenderTimeout, config(kRender, kRenderTimeOut, kDefaultTimeout));
    store<uint32_t>(kVertexTimeout, config(kRender, kVertexTimeOut, kDefaultTimeout));
    store<uint32_t>(kVSyncTimeout, config(kRender, kVSyncTimeOut, kDefaultTimeout));
    store<uint32_t>(kShareModifier, 0);
    store<uint32_t>(kModifierFromOpaque, 1);
    store<uint32_t>(kOptionFlags, kDefaultListOptions);
    store<uint32_t>(kOptionFlags, load<uint32_t>(kOptionFlags) | 0);   // the library ors in a zero flag word
    store<uint32_t>(kOffsetFirst, 0);
    store<uint32_t>(kOffsetSecond, 0);
    call_game(kNoopHook);
}

// pvr_setup_core_registers: the PowerVR core set-up of kmiInitializeHardware. Reads the PVR's ID and revision: a
// genuine CLX2 (ID 17FD11DB) of revision 17 or later is revision class 6 (with its own SDRAM_CFG and ISP_FEED_CFG
// values), everything else class 5. The system-bus revision (SB_SBREV) picks the library's feature bits (0C23A660)
// and the span-sorter configuration. Then programs the texture-memory interface, the frame buffer (640 x 480 clip,
// line stride 160), culling, sampling, the background plane, fog defaults and the parameter-read control. A class
// other than 6 stops here for good (the library spins forever). Finally clears the 8 MB of texture memory a word at
// a time through sq_copy_words. Returns 1.
int32_t pvr_setup_core_registers() {
    constexpr uint32_t kIdOffset = 0, kRevisionOffset = reg::kPvrRevision - reg::kPvrId;
    constexpr uint32_t kGenuineId = 0x17FD11DB, kBrokenRevision = 1, kFirstClass6Revision = 17;
    constexpr uint32_t kClass5 = 5, kClass6 = 6;
    constexpr uint32_t kSdramConfigClass5 = 0x0DD18957, kSdramConfigClass6 = 0x15D1C951;
    constexpr uint32_t kIspFeedClass6 = 0x00800408;
    constexpr uint32_t kSystemBusRevision = kUncached | reg::kSbRevision;
    constexpr uint32_t kSpanSortDefault = 0x101, kSpanSortRevisions4To6 = 0x00010101;
    constexpr uint32_t kHardwareOption = 0x0C23A678, kOptionClockDivider = 1, kVclkDivider = 0x00800000;
    constexpr uint32_t kClipX640 = 0x02800000, kClipY480 = 0x01E00000;
    constexpr uint32_t kBurstClass6 = 0x00093F39, kBurstClass5 = 0x00092039;
    constexpr uint32_t kOne = 0x3F800000;              // 1.0f
    constexpr uint32_t kBackgroundDepthValue = 0x3727C5A0;   // 0.00001f
    constexpr uint32_t kBackgroundTagValue = 0x01203000;
    constexpr uint32_t kParamConfigClass6 = 0x0027DF77, kParamConfigClass5 = 0x0007DF77;
    constexpr uint32_t kHangLoop = 0x0C057408;
    constexpr uint32_t kTextureMemory32 = 0xA5000000, kTextureWords = 0x00200000;
    constexpr uint32_t kClearLoop = 0x0C05742C;
    // The original's frame: four saved registers and pr (20 bytes), the zero word the clear copies (+0) and the ID
    // read back (+4).
    constexpr uint32_t kFrameBytes = 28, kZeroWord = 0;
    GuestFrame frame(kFrameBytes);
    auto write = [](uint32_t offset, uint32_t value) { call_game(kPvrWriteRegister, offset, value); };

    uint32_t sdramConfig = kSdramConfigClass5;
    store<uint32_t>(kIspFeedShadow, 0);
    const uint32_t id = call_game<uint32_t>(kPvrReadRegister, kIdOffset);
    const uint32_t revision = call_game<uint32_t>(kPvrReadRegister, kRevisionOffset);
    store<uint32_t>(kRevisionClass, kClass5);
    if (id != kGenuineId || revision == kBrokenRevision) {
        store<uint32_t>(kRevisionClass, kClass5);
    } else if (revision >= kFirstClass6Revision) {
        store<uint32_t>(kRevisionClass, kClass6);
        store<uint32_t>(kIspFeedShadow, kIspFeedClass6);
        sdramConfig = kSdramConfigClass6;
    }

    uint32_t spanSort = kSpanSortDefault;
    switch (load<uint32_t>(kSystemBusRevision)) {
        case 0:
            store<uint32_t>(kLibraryFlags, 0);
            spanSort = 0;
            break;
        case 1:
            store<uint32_t>(kLibraryFlags, 1);
            spanSort = 0;
            break;
        case 2: store<uint32_t>(kLibraryFlags, 3); break;
        case 4:
        case 5:
        case 6:
            store<uint32_t>(kLibraryFlags, 127);
            spanSort = kSpanSortRevisions4To6;
            break;
        case 8: store<uint32_t>(kLibraryFlags, 31); break;
        case 9: store<uint32_t>(kLibraryFlags, 15); break;
        default: store<uint32_t>(kLibraryFlags, 143); break;
    }

    write(kSdramConfig, sdramConfig);
    write(kSdramRefresh, 32);
    write(kSoftReset, 0);
    write(kTextureControl, 3);
    write(kFbWriteControl, 9);
    const bool divideClock = (load<uint32_t>(kHardwareOption) & kOptionClockDivider) != 0;
    call_game(kPvrWriteRegisterThunk, kFbReadControl, divideClock ? kVclkDivider : 0u);
    write(kFbReadSize, 0);
    write(kFbClipX, kClipX640);
    write(kFbClipY, kClipY480);
    if (load<uint32_t>(kRevisionClass) == kClass6) {
        write(kFbBurstControl, kBurstClass6);
        write(kIspFeedConfig, load<uint32_t>(kIspFeedShadow));
    } else {
        write(kFbBurstControl, kBurstClass5);
    }
    write(kFbLineStride, 160);
    write(kShadowScale, 0);
    write(kCullValue, kOne);
    write(kPerpendicularValue, 0);
    write(kSpanSortConfig, spanSort);
    write(kFogColorRam, kGrey);
    write(kFogColorVertex, kGrey);
    write(kFogClampMin, 0);
    write(kFogClampMax, 0xFFFFFFFF);
    write(kHalfOffset, 7);
    write(kBackgroundDepth, kBackgroundDepthValue);
    write(kBackgroundTag, kBackgroundTagValue);
    write(kShadowScale, 1);
    if (load<uint32_t>(kRevisionClass) != kClass6) {
        for (;;) loop_back_edge(kHangLoop);
    }
    write(kParamConfig, load<uint32_t>(kRevisionClass) == kClass6 ? kParamConfigClass6 : kParamConfigClass5);

    store<uint32_t>(frame[kZeroWord], 0);
    for (uint32_t word = 0; word < kTextureWords; ++word) {
        call_game(kCopyWords, kTextureMemory32 + 4 * word, frame[kZeroWord], 4u);
        if (word + 1 < kTextureWords) loop_back_edge(kClearLoop);
    }
    return 1;
}

// kmiInitializeDMA: sets up SH-4 DMA channel 2, which feeds the tile accelerator: clears its source, destination
// and count, sets its mode (CHCR2 0x12C0: source incrementing, external request, burst, 32-byte units) and enables
// the controller (DMAOR 0x8201); sets the texture bus of channel 0 to 64 bits (SB_LMMODE0 0) and points both store
// queues at the TA area. Then empties the TA DMA queue: write and start cursors and the sequence key 0, the running
// transfer set to entry 7 of bank 1, and every entry's state word to 0 (bank 0) or 8 (bank 1).
void kmi_initialize_dma() {
    constexpr uint32_t kChannel2 = reg::kSh4DmacBase + 0x20;
    constexpr uint32_t kSource2 = kChannel2 + 0x0, kDestination2 = kChannel2 + 0x4, kCount2 = kChannel2 + 0x8;
    constexpr uint32_t kControl2 = kChannel2 + 0xC;
    constexpr uint32_t kChannel2Mode = 0x12C0, kDmaEnable = 0x8201;
    constexpr uint32_t kTextureBus0 = kUncached | reg::kSbLmmode0;
    constexpr uint32_t kQueueAreaTa = 0x10;            // QACR: area 4 (the TA FIFO)
    constexpr uint32_t kWriteCursors = 0x0C20F63C, kBankCursors = 0x0C20F648, kSequence = 0x0C20F644;
    constexpr uint32_t kRunningEntry = 0x0C20F650, kRunningBank = 0x0C20F654;
    constexpr uint32_t kQueueEntries = 0x0C20F43C, kBankBytes = 256, kEntryBytes = 32, kEntryState = 24;
    constexpr uint32_t kSecondBankState = 8;
    constexpr uint32_t kQueueLoop = 0x0C0545CE;

    (void)load<uint32_t>(kControl2);                   // read and discarded by the library
    store<uint32_t>(kSource2, 0);
    store<uint32_t>(kDestination2, 0);
    store<uint32_t>(kCount2, 0);
    store<uint32_t>(kControl2, kChannel2Mode);
    store<uint32_t>(reg::kSh4Dmaor, kDmaEnable);
    store<uint32_t>(kTextureBus0, 0);
    store<uint32_t>(reg::kSh4Qacr0, kQueueAreaTa);
    store<uint32_t>(reg::kSh4Qacr1, kQueueAreaTa);
    store<uint32_t>(kWriteCursors, 0);
    store<uint32_t>(kWriteCursors + 4, 0);
    store<uint32_t>(kBankCursors, 0);
    store<uint32_t>(kBankCursors + 4, 0);
    store<uint32_t>(kSequence, 0);
    store<uint32_t>(kRunningEntry, 7);
    store<uint32_t>(kRunningBank, 1);
    for (uint32_t entry = 0; entry < kBankBytes; entry += kEntryBytes) {
        store<uint32_t>(kQueueEntries + entry + kEntryState, 0);
        store<uint32_t>(kQueueEntries + kBankBytes + entry + kEntryState, kSecondBankState);
        if (entry + kEntryBytes < kBankBytes) loop_back_edge(kQueueLoop);
    }
}

// kmiInitializeTA: resets the tile accelerator (SOFTRESET bit 0 set, then cleared), initialises DMA, and sets the
// default memory sizes ta_set_list_options lays the TA buffers out from: 0C23AAA4 = 8 MB, 0C23AAAC = 6 MB (copied to
// 0C23AAB0), the first parameter base 0C23AAC8 = half of 0C23AAA4; clears 0C23AAE8 and sets the list direction 1.
void kmi_initialize_ta() {
    constexpr uint32_t kResetTa = 1;
    constexpr uint32_t kInitializeDma = 0x0C054580;    // kmiInitializeDMA()
    constexpr uint32_t kTaMemoryBytes = 0x0C23AAA4, kTaBufferBytes = 0x0C23AAAC, kTaBufferCopy = 0x0C23AAB0;
    constexpr uint32_t kParameterBases = 0x0C23AAC8, kWordAAE8 = 0x0C23AAE8, kDirection = 0x0C23AB08;
    constexpr uint32_t kFrameBytes = 4;                // pr
    GuestFrame frame(kFrameBytes);
    call_game(kPvrWriteRegister, kSoftReset, kResetTa);
    call_game(kPvrWriteRegister, kSoftReset, 0u);
    call_game(kInitializeDma);
    store<uint32_t>(kTaMemoryBytes, 0x00800000);
    store<uint32_t>(kTaBufferBytes, 0x00600000);
    store<uint32_t>(kTaBufferCopy, load<uint32_t>(kTaBufferBytes));
    store<uint32_t>(kParameterBases, load<uint32_t>(kTaMemoryBytes) >> 1);
    store<uint32_t>(kWordAAE8, 0);
    store<uint32_t>(kDirection, 1);
}

// kmiInitializeFog: default fog: density 0xFF07 (mantissa 255, exponent 7), grey table and vertex fog colours, and
// a linear table falling from 255 to 128 (each entry the pair of bytes (255 - i, 254 - i)).
void kmi_initialize_fog() {
    constexpr uint32_t kDefaultDensity = 0xFF07;
    constexpr uint32_t kFirstFogValue = 255;
    constexpr uint32_t kFogLoop = 0x0C0574CE;
    constexpr uint32_t kFrameBytes = 24;               // r10-r14 and pr
    GuestFrame frame(kFrameBytes);
    call_game(kPvrWriteRegister, kFogDensity, kDefaultDensity);
    call_game(kPvrWriteRegister, kFogColorVertex, kGrey);
    call_game(kPvrWriteRegister, kFogColorRam, kGrey);
    for (uint32_t entry = 0; entry < kFogTableEntries; ++entry) {
        const uint32_t high = (kFirstFogValue - entry) & 0xFF, low = (kFirstFogValue - 1 - entry) & 0xFF;
        call_game(kPvrWriteRegister, kFogTable + 4 * entry, (high << 8 | low) & 0xFFFF);
        if (entry + 1 < kFogTableEntries) loop_back_edge(kFogLoop);
    }
}

// kmiInitializeHardware: brings up the PowerVR: core registers, the tile accelerator, the texture-memory layout
// (gfx_init_hardware_config), the interrupt state (kamui_init_state) and fog; sets the vertex buffer size (1 MB)
// and clears the tile counts and 0C23AAC0; then applies the packed list options (ta_set_list_options, which takes
// them as its fifth argument on the stack, the sixth being 0). The library also loads the four parameter-area
// starts of parity 0 (shifted right by 7) into the argument registers, but the callee never reads them.
void kmi_initialize_hardware() {
    constexpr uint32_t kNoop = 0x0C058AC0;             // util_noop_3()
    constexpr uint32_t kSetupCoreRegisters = 0x0C057182, kInitializeTa = 0x0C059640;
    constexpr uint32_t kInitHardwareConfig = 0x0C054BE0, kInitInterruptState = 0x0C057A20;
    constexpr uint32_t kInitializeFog = 0x0C0574A0;
    constexpr uint32_t kSetListOptions = 0x0C059686;   // ta_set_list_options(options, 0 on the stack)
    constexpr uint32_t kBufferBytes = 0x0C23AAB4, kTilesX = 0x0C23AAB8, kTilesY = 0x0C23AABC;
    constexpr uint32_t kWordAAC0 = 0x0C23AAC0;
    constexpr uint32_t kDefaultBufferBytes = 0x00100000;
    constexpr uint32_t kFrameBytes = 8;                // r14 and pr
    GuestFrame frame(kFrameBytes);
    call_game(kNoop);
    call_game(kSetupCoreRegisters);
    call_game(kInitializeTa);
    call_game(kInitHardwareConfig);
    call_game(kInitInterruptState);
    call_game(kInitializeFog);
    store<uint32_t>(kBufferBytes, kDefaultBufferBytes);
    store<uint32_t>(kTilesX, 0);
    store<uint32_t>(kTilesY, 0);
    store<uint32_t>(kWordAAC0, 0);
    PushedWords pushed{0u, load<uint32_t>(kOptionFlags)};
    call_game(kSetListOptions);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C057520, kamui_config_lookup, game::sdk::kamui_config_lookup)
VS2_GAME_FUNCTION(0x0C057584, kamui_prepare_state, game::sdk::kamui_prepare_state)
VS2_GAME_FUNCTION(0x0C057182, pvr_setup_core_registers, game::sdk::pvr_setup_core_registers)
VS2_GAME_FUNCTION(0x0C054580, kmiInitializeDMA, game::sdk::kmi_initialize_dma)
VS2_GAME_FUNCTION(0x0C059640, kmiInitializeTA, game::sdk::kmi_initialize_ta)
VS2_GAME_FUNCTION(0x0C0574A0, kmiInitializeFog, game::sdk::kmi_initialize_fog)
VS2_GAME_FUNCTION(0x0C057882, kmiInitializeHardware, game::sdk::kmi_initialize_hardware)
