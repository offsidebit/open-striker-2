// Initialising the tile accelerator from a configuration block (presumably the Katana kmInitDevice step): the hardware
// options and TA state are reset, the frame geometry and latency model set, the vertex buffer split between the
// five list types by the block's percentages, the list masks, block size codes and per-slot list blocks worked
// out, texture memory reserved, and everything the TA re-initialisation needs recorded in the display block
// (0C20F31C, see ta_render_targets.cpp) before the TA is brought up.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Configuration block fields.
constexpr uint32_t kConfigFlags = 4;           // bits 0, 1, 5 copied below; 0x10: single buffer; 0x10000: direct
constexpr uint32_t kConfigSurfaces = 8;        // address of two words: the render target surfaces
constexpr uint32_t kConfigSecond = 16, kConfigHeight = 20, kConfigTextureReserve = 28;
constexpr uint32_t kConfigListRecord = 32;     // address of a record that receives the list set-up
constexpr uint32_t kConfigVertexBuffer = 36, kConfigVertexBytes = 40;
constexpr uint32_t kConfigListShares = 44;     // five floats: percentage of the vertex buffer per list type
constexpr uint32_t kConfigLatency = 92;
constexpr uint32_t kFlagClearFrames = 1, kFlagCustomHeight = 2, kFlagBit5 = 0x20, kFlagSingleBuffer = 0x10;
constexpr uint32_t kFlagDirect = 0x10000, kFlagBit20 = 0x100000;

// Display block fields.
constexpr uint32_t kDisplayBlock = 0x0C20F31C;
constexpr uint32_t kListSizes = 4;             // five words after the list record's address at +0
constexpr uint32_t kCustomHeight = 24, kFrameRequests = 28, kTargetWord = 68, kInitState = 84;
constexpr uint32_t kTextureBytes = 88, kTextureReserve = 92, kTextureExtra = 96, kTextureMinimum = 100;

constexpr uint32_t kListTypes = 5;
constexpr uint32_t kVertexListAlignment = 32, kListSizeAlignment = 8, kListHeaderBytes = 16;
constexpr uint32_t kOpaqueMinimum = 56;        // with 0C23A660 bit 6 the opaque list gets 56 more when smaller

constexpr uint32_t kGeometryFormat = 255;
constexpr uint32_t kTaInitialised = 0x80000000;

// Globals.
constexpr uint32_t kSingleBuffer = 0x0C23A9A0, kListMemory = 0x0C23AA9C;
constexpr uint32_t kWordAA8C = 0x0C23AA8C;          // 1 unless configuration bit 20 is set (use not established)
constexpr uint32_t kAlwaysStartLists = 0x0C18AD48, kTaInitState = 0x0C18AD44;
constexpr uint32_t kPassFlags = 0x0C23A660, kOpaquePad = 0x40;
constexpr uint32_t kEnabledLists = 0x0C23AAC4, kTextureMemory = 0x0C23A670, kBufferBytes = 0x0C23AAB4;
constexpr uint32_t kFillingSlot = 0x0C23A9B8, kCurrentSlot = 0x0C23A9C0, kSlotStates = 0x0C23A9A8;
constexpr uint32_t kListEndPending = 0x0C23A868, kRenderStartPending = 0x0C23A9D0, kHoldBase = 0x0C23A690;
constexpr int32_t kSlotFilling = 2;
constexpr uint32_t kUsedWords = 0x0C20F404;        // words already used in each list
constexpr uint32_t kSlotBlocks = 0x0C20F3A8;       // 5-word blocks, one per frame slot
constexpr uint32_t kCurrentBlock = 0x0C20F3D0, kCurrentBlockCopy = 0x0C20F3E4;
constexpr uint32_t kListCursors = 0x0C20F384;      // four words
constexpr uint32_t kSlotBlocksPointer = 0x0C20F394, kCurrentBlockPointer = 0x0C20F398;
constexpr uint32_t kSlotBlockTable = 0x0C20F3A0;   // one pointer per slot
constexpr uint32_t kListRecordWord4 = 0x0C18AC04;
constexpr uint32_t kHwOptionTable = 0x0C12B4D0, kHwOptionKey = 0x0C12B4DC;
constexpr uint32_t kLargeTextureLimit = 0x400000, kSmallTextureLimit = 0x200000;

constexpr uint32_t kInitHardware = 0x0C054BE0;     // gfx_init_hardware_config()
constexpr uint32_t kResetTaState = 0x0C05150E;     // ta_reset_state()
constexpr uint32_t kSetGeometry = 0x0C04AB40;      // ta_set_frame_geometry(format, custom, height), r14 lent
constexpr uint32_t kChangeLatencyModel = 0x0C050400;   // kmChangeLatencyModel(kind, value)
constexpr uint32_t kBuildListMask = 0x0C050AF0;    // ta_build_list_mask(five counts) -> lists in use
constexpr uint32_t kPackListOptions = 0x0C050C36;  // ta_pack_list_options(four counts, [fifth, size mode])
constexpr uint32_t kStoreObjectBufferSize = 0x0C050F64;   // ta_store_object_buffer_size(options)
constexpr uint32_t kLayoutListBlocks = 0x0C051058; // ta_layout_list_blocks(four sizes, [fifth, 0, slots])
constexpr uint32_t kCopyDummyGlobalData = 0x0C050DE0;    // kmiCopyDummyGlobalData(slots)
constexpr uint32_t kGetHwOption = 0x0C057520;      // cfg_get_hw_option(table, key, 0)
constexpr uint32_t kAllocTextureBanks = 0x0C054F40;    // tex_alloc_bank_pair(bytes, out first, out second)
constexpr uint32_t kSetListOptions = 0x0C059686;   // ta_set_list_options([options])
constexpr uint32_t kReinitialise = 0x0C051300;     // ta_reinitialise(state), reads r12

constexpr int32_t kErrorTextureMemory = 3;

// The original's frame: r8..r14, fr15, pr and 104 bytes of locals.
constexpr uint32_t kOptions = 0;             // the packed list options
constexpr uint32_t kSlotCount = 4;           // frame slots: 2, or 1 in single-buffer mode
constexpr uint32_t kLargestList = 8;         // index of the largest list size
constexpr uint32_t kCustom = 12, kClear = 16, kTargetValue = 32;   // 0/1 copies of configuration bits 1, 0, !5
constexpr uint32_t kFlagCopies = 36;         // direct mode: five masked flag words
constexpr uint32_t kBankFirst = 56, kBankSecond = 60;
constexpr uint32_t kSizes = 64;              // five list sizes in bytes
constexpr uint32_t kShares = 84;             // five percentages

// Lends a value to a register the original holds it in across its calls (a callee reads it, or saves it where a
// later routine may read it), and restores the register when the scope ends.
class LentRegister {
public:
    LentRegister(uint32_t index, uint32_t value) : index_(index), saved_(g_cpu.r[index]) { g_cpu.r[index] = value; }
    ~LentRegister() { g_cpu.r[index_] = saved_; }
    LentRegister(const LentRegister&) = delete;
    LentRegister& operator=(const LentRegister&) = delete;

private:
    uint32_t index_, saved_;
};

uint32_t flag_bit(uint32_t config, uint32_t bit) { return (load<uint32_t>(config + kConfigFlags) & bit) != 0 ? 1 : 0; }

// `bytes` scaled by `share` percent, as the compiler converts between unsigned integers and floats.
uint32_t share_of(uint32_t bytes, float share) {
    constexpr float kTwoTo32 = 4294967296.0f, kTwoTo31 = 2147483648.0f, kHundred = 100.0f;
    float total = static_cast<float>(static_cast<int32_t>(bytes));
    if (static_cast<int32_t>(bytes) < 0) total = total + kTwoTo32;
    float scaled = share * total;
    scaled = scaled / kHundred;
    if (!(kTwoTo31 > scaled)) scaled = scaled - (kTwoTo31 + kTwoTo31);
    return op_ftrc(scaled);
}

// Splits `bytes` of vertex buffer between the five list types: the percentages (scaled down to a total of 100 when
// they exceed it), each share a multiple of 8, the opaque list padded when asked, the excess over the buffer taken
// from the largest list (then aligned to 32), and 16 bytes of each used list kept for its header.
void split_vertex_buffer(uint32_t config, uint32_t frame, uint32_t bytes) {
    constexpr float kHundred = 100.0f;
    const uint32_t sizes = frame + kSizes, shares = frame + kShares;
    for (uint32_t list = 0; list < kListTypes; ++list) store<uint32_t>(sizes + 4 * list, 0);
    float sum = 0.0f;
    for (uint32_t list = 0; list < kListTypes; ++list) sum = sum + load<float>(config + kConfigListShares + 4 * list);
    // The original keeps the sum in fr15, which its later callees see.
    g_cpu.fr.f[15] = sum;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const float share = load<float>(config + kConfigListShares + 4 * list);
        store<float>(shares + 4 * list, sum > kHundred ? (share * kHundred) / sum : share);
    }
    for (uint32_t list = 0; list < kListTypes; ++list) {
        store<uint32_t>(sizes + 4 * list,
                        share_of(bytes, load<float>(shares + 4 * list)) & ~(kListSizeAlignment - 1));
    }
    if ((load<uint32_t>(kPassFlags) & kOpaquePad) && load<uint32_t>(sizes) < kOpaqueMinimum) {
        store<uint32_t>(sizes, load<uint32_t>(sizes) + kOpaqueMinimum);
    }
    // The index of the largest size stays in its frame word; it is left as it was when no size is positive.
    int32_t largest = -1;
    uint32_t total = 0;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const uint32_t size = load<uint32_t>(sizes + 4 * list);
        total += size;
        if (static_cast<int32_t>(size) > largest) {
            store<uint32_t>(frame + kLargestList, list);
            largest = static_cast<int32_t>(size);
        }
    }
    if (total > bytes) {
        const uint32_t trimmed = sizes + 4 * load<uint32_t>(frame + kLargestList);
        store<uint32_t>(trimmed, load<uint32_t>(trimmed) - (total - bytes));
        store<uint32_t>(trimmed, load<uint32_t>(trimmed) & ~(kVertexListAlignment - 1));
    }
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const uint32_t size = sizes + 4 * list;
        if (load<uint32_t>(size) != 0) store<uint32_t>(size, load<uint32_t>(size) - kListHeaderBytes);
    }
}

// Double-buffered set-up: latency model, vertex buffer split, list mask, codes and blocks for each frame slot.
void set_up_buffered_lists(uint32_t config, uint32_t frame) {
    store<uint32_t>(kAlwaysStartLists, 0);
    if (load<uint32_t>(config + kConfigFlags) & kFlagSingleBuffer) {
        store<uint32_t>(kSingleBuffer, 1);
        store<uint32_t>(kWordAA8C, 1);
    } else {
        store<uint32_t>(kSingleBuffer, 0);
    }
    call_game(kChangeLatencyModel, load<uint32_t>(kSingleBuffer), load<uint32_t>(config + kConfigLatency));

    store<uint32_t>(kListMemory, load<uint32_t>(config + kConfigVertexBuffer));
    uint32_t bytes = load<uint32_t>(config + kConfigVertexBytes);
    if (load<uint32_t>(kListMemory) & (kVertexListAlignment - 1)) {
        bytes -= kVertexListAlignment - (load<uint32_t>(kListMemory) & (kVertexListAlignment - 1));
        store<uint32_t>(kListMemory, (load<uint32_t>(kListMemory) + kVertexListAlignment - 1) &
                                         ~(kVertexListAlignment - 1));
    }
    if (load<uint32_t>(kSingleBuffer) == 0) bytes >>= 1;   // two frame slots share the buffer
    split_vertex_buffer(config, frame, bytes);

    const uint32_t sizes = frame + kSizes;
    const auto size = [sizes](uint32_t list) { return load<uint32_t>(sizes + 4 * list); };
    const uint32_t listRecord = load<uint32_t>(config + kConfigListRecord);
    store<uint32_t>(kDisplayBlock, listRecord);
    for (uint32_t list = 0; list < kListTypes; ++list) {
        store<uint32_t>(kDisplayBlock + kListSizes + 4 * list, size(list));
    }
    {
        PushedWords fifth{size(4)};
        call_game(kBuildListMask, size(0), size(1), size(2), size(3));
    }
    constexpr uint32_t kRecordEnabledLists = 16;
    store<uint32_t>(load<uint32_t>(config + kConfigListRecord) + kRecordEnabledLists, load<uint32_t>(kEnabledLists));
    for (uint32_t list = 0; list < kListTypes; ++list) store<uint32_t>(kUsedWords + 4 * list, 0);
    uint32_t options;
    {
        PushedWords stacked{0, size(4)};
        options = call_game<uint32_t>(kPackListOptions, size(0), size(1), size(2), size(3));
    }
    store<uint32_t>(frame + kOptions, options);
    call_game(kStoreObjectBufferSize, options);
    if (load<uint32_t>(kSingleBuffer) == 1) store<uint32_t>(frame + kSlotCount, 1);
    {
        PushedWords stacked{load<uint32_t>(frame + kSlotCount), 0, size(4)};
        call_game(kLayoutListBlocks, size(0), size(1), size(2), size(3));
    }

    for (uint32_t word = 0; word < kListTypes; ++word) {
        store<uint32_t>(kCurrentBlock + 4 * word, load<uint32_t>(kSlotBlocks + 4 * word));
    }
    for (uint32_t word = 0; word < kListTypes; ++word) {
        store<uint32_t>(kCurrentBlockCopy + 4 * word, load<uint32_t>(kCurrentBlock + 4 * word));
    }
    for (uint32_t word = 0; word < 4; ++word) store<uint32_t>(kListCursors + 4 * word, 0);
    store<uint32_t>(kSlotBlocksPointer, kSlotBlocks);
    store<uint32_t>(kCurrentBlockPointer, kCurrentBlock);
    constexpr uint32_t kSlotBlockBytes = 20;
    for (uint32_t slot = 0; slot < load<uint32_t>(frame + kSlotCount); ++slot) {
        store<uint32_t>(kSlotBlockTable + 4 * slot, kSlotBlocks + kSlotBlockBytes * slot);
    }
    call_game(kCopyDummyGlobalData, load<uint32_t>(frame + kSlotCount));
    for (uint32_t word = 0; word < kListTypes; ++word) {
        const uint32_t entry = load<uint32_t>(kCurrentBlockPointer) + 4 * word;
        store<uint32_t>(entry, load<uint32_t>(entry) + 4 * load<uint32_t>(kUsedWords + 4 * word));
    }
}

// Direct mode: one slot, filled straight away; the list mask and codes come from the list record's flag bits.
void set_up_direct_lists(uint32_t config, uint32_t frame) {
    store<uint32_t>(kWordAA8C, 1);
    store<uint32_t>(kAlwaysStartLists, 1);
    store<uint32_t>(kCurrentSlot, load<uint32_t>(kFillingSlot));
    store<int32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), kSlotFilling);
    store<uint32_t>(kListEndPending, 0);
    store<uint32_t>(kRenderStartPending, 1);

    const uint32_t flags = frame + kFlagCopies;
    store<uint32_t>(frame + kSlotCount, flags);   // the original reuses the slot-count word as a pointer here
    constexpr uint32_t kRecordListFlags = 16;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const uint32_t record = load<uint32_t>(config + kConfigListRecord);
        store<uint32_t>(flags + 4 * list, load<uint32_t>(record + kRecordListFlags) & (1u << list));
    }
    const auto flag = [flags](uint32_t list) { return load<uint32_t>(flags + 4 * list); };
    uint32_t options;
    {
        // The mask call's word stays pushed during the option packing, as in the original.
        PushedWords fifthMask{flag(4)};
        call_game(kBuildListMask, flag(0), flag(1), flag(2), flag(3));
        PushedWords stacked{1, flag(4)};
        options = call_game<uint32_t>(kPackListOptions, flag(0), flag(1), flag(2), flag(3));
    }
    store<uint32_t>(frame + kOptions, options);
    call_game(kStoreObjectBufferSize, options);
}

}  // namespace

// ta_init_device: brings the tile accelerator up from the configuration block `config` (see the top of the file).
// Returns 3 when the texture memory left is below the display block's minimum, tex_alloc_bank_pair's error, or
// ta_reinitialise's result.
int32_t ta_init_device(uint32_t config) {
    const SavedCalleeSavedFloats savedFloats;   // the original saves fr15, which it uses for the share sum
    GuestFrame frame(140);
    // The original keeps `config` in r14 for its whole body (the geometry routine and others save it on their
    // stacks) and r12 = 0, which ta_reinitialise reads.
    const LentRegister configRegister(14, config);
    g_cpu.fr.f[15] = 0.0f;
    store<uint32_t>(frame[kSlotCount], 2);
    call_game(kInitHardware);
    call_game(kResetTaState);
    const LentRegister zeroRegister(12, 0);
    store<uint32_t>(kDisplayBlock + kInitState, 0);
    store<uint32_t>(frame[kClear], flag_bit(config, kFlagClearFrames));
    store<uint32_t>(frame[kTargetValue], flag_bit(config, kFlagBit5) ^ 1);
    store<uint32_t>(frame[kCustom], flag_bit(config, kFlagCustomHeight));
    store<uint32_t>(kWordAA8C, flag_bit(config, kFlagBit20) ^ 1);
    call_game(kSetGeometry, ContextPointer{config}, kGeometryFormat, load<uint32_t>(frame[kCustom]),
              load<uint32_t>(config + kConfigHeight));
    if (load<uint32_t>(config + kConfigFlags) & kFlagDirect) set_up_direct_lists(config, frame[0]);
    else set_up_buffered_lists(config, frame[0]);

    // Texture memory: what is left after the reserved area (rounded up to 8) and the display's extra words.
    const uint32_t display = kDisplayBlock;
    store<uint32_t>(display + kTextureReserve, load<uint32_t>(config + kConfigTextureReserve));
    if (load<uint32_t>(display + kTextureReserve) & 7) {
        store<uint32_t>(display + kTextureReserve, (load<uint32_t>(display + kTextureReserve) + 7) & ~7u);
    }
    store<uint32_t>(display + kTextureBytes, (load<uint32_t>(kTextureMemory) -
                                              4 * load<uint32_t>(display + kTextureReserve) -
                                              2 * load<uint32_t>(display + kTextureExtra)) >> 1);
    const bool largeTextures = call_game<uint32_t>(kGetHwOption, kHwOptionTable, kHwOptionKey, 0) == 1;
    const uint32_t limit = largeTextures ? kLargeTextureLimit : kSmallTextureLimit;
    if (load<uint32_t>(display + kTextureBytes) > limit) store<uint32_t>(display + kTextureBytes, limit);
    const uint32_t textureBytes = load<uint32_t>(display + kTextureBytes);
    if (textureBytes < load<uint32_t>(display + kTextureMinimum)) return kErrorTextureMemory;
    const uint32_t error =
        call_game<uint32_t>(kAllocTextureBanks, textureBytes, frame[kBankFirst], frame[kBankSecond]);
    if (error != 0) return static_cast<int32_t>(error);
    store<uint32_t>(kBufferBytes, load<uint32_t>(display + kTextureBytes));
    {
        PushedWords stacked{0, ~load<uint32_t>(frame[kCustom]) & load<uint32_t>(frame[kOptions])};
        call_game(kSetListOptions);
    }
    if (load<uint32_t>(config + kConfigFlags) & kFlagDirect) store<uint32_t>(kListEndPending, 1);

    const auto listRecord = [config] { return load<uint32_t>(config + kConfigListRecord); };
    store<uint32_t>(listRecord(), kCurrentBlock);
    store<uint32_t>(listRecord() + 4, kListRecordWord4);
    store<uint32_t>(listRecord() + 8, kListCursors);
    store<uint32_t>(listRecord() + 12, kSlotBlockTable);
    store<uint32_t>(display + kCustomHeight, load<uint32_t>(frame[kCustom]));
    store<uint32_t>(kHoldBase, load<uint32_t>(frame[kCustom]));
    // The two frame buffer requests (surface, second, height, clear) and the render target arguments.
    const auto surface = [config](uint32_t index) {
        return load<uint32_t>(load<uint32_t>(config + kConfigSurfaces) + 4 * index);
    };
    store<uint32_t>(display + kFrameRequests, surface(0));
    store<uint32_t>(display + kFrameRequests + 4, load<uint32_t>(config + kConfigSecond));
    store<uint32_t>(display + kFrameRequests + 8, load<uint32_t>(config + kConfigHeight));
    store<uint32_t>(display + kFrameRequests + 12, load<uint32_t>(frame[kClear]));
    store<uint32_t>(display + kFrameRequests + 16, surface(1));
    store<uint32_t>(display + kFrameRequests + 20, load<uint32_t>(config + kConfigSecond));
    store<uint32_t>(display + kFrameRequests + 24, load<uint32_t>(config + kConfigHeight));
    store<uint32_t>(display + kFrameRequests + 28, load<uint32_t>(frame[kClear]));
    store<uint32_t>(display + kFrameRequests + 32, surface(0));
    store<uint32_t>(display + kFrameRequests + 36, surface(1));
    store<uint32_t>(display + kTargetWord, load<uint32_t>(frame[kTargetValue]));
    store<uint32_t>(kTaInitState, kTaInitialised);
    return call_game<int32_t>(kReinitialise, load<uint32_t>(display + kInitState));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0504E0, ta_init_device, game::gfx::ta_init_device)
