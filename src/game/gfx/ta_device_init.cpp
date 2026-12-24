// Initialising the tile accelerator from a configuration block (presumably the Katana kmInitDevice step): the hardware
// options and TA state are reset, the frame geometry and latency model set, the vertex buffer split between the
// five list types by the block's percentages, the list masks, block size codes and per-slot list blocks worked
// out, texture memory reserved, and everything the TA re-initialisation needs recorded in the display block
// (0C20F31C, see ta_render_targets.cpp) before the TA is brought up.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "sdk/functions.h"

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

constexpr int32_t kErrorTextureMemory = 3;

// What the steps of the set-up share: the packed list options, the frame slots (2, or 1 in single-buffer mode) and
// the list sizes in bytes.
struct ListSetup {
    uint32_t options = 0, slots = 2;
    uint32_t sizes[kListTypes] = {};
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
void split_vertex_buffer(uint32_t config, uint32_t (&sizes)[kListTypes], uint32_t bytes) {
    constexpr float kHundred = 100.0f;
    float shares[kListTypes];
    float sum = 0.0f;
    for (uint32_t list = 0; list < kListTypes; ++list) sum = sum + load<float>(config + kConfigListShares + 4 * list);
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const float share = load<float>(config + kConfigListShares + 4 * list);
        shares[list] = sum > kHundred ? (share * kHundred) / sum : share;
    }
    for (uint32_t list = 0; list < kListTypes; ++list) {
        sizes[list] = share_of(bytes, shares[list]) & ~(kListSizeAlignment - 1);
    }
    if ((load<uint32_t>(kPassFlags) & kOpaquePad) && sizes[0] < kOpaqueMinimum) {
        sizes[0] += kOpaqueMinimum;
    }
    int32_t largest = -1;
    uint32_t total = 0, largestList = 0;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const uint32_t size = sizes[list];
        total += size;
        if (static_cast<int32_t>(size) > largest) {
            largestList = list;
            largest = static_cast<int32_t>(size);
        }
    }
    if (total > bytes) {
        sizes[largestList] = (sizes[largestList] - (total - bytes)) & ~(kVertexListAlignment - 1);
    }
    for (uint32_t& size : sizes) {
        if (size != 0) size -= kListHeaderBytes;
    }
}

// Double-buffered set-up: latency model, vertex buffer split, list mask, codes and blocks for each frame slot.
void set_up_buffered_lists(uint32_t config, ListSetup& setup) {
    store<uint32_t>(kAlwaysStartLists, 0);
    if (load<uint32_t>(config + kConfigFlags) & kFlagSingleBuffer) {
        store<uint32_t>(kSingleBuffer, 1);
        store<uint32_t>(kWordAA8C, 1);
    } else {
        store<uint32_t>(kSingleBuffer, 0);
    }
    call::kmChangeLatencyModel(load<uint32_t>(kSingleBuffer), load<uint32_t>(config + kConfigLatency));

    store<uint32_t>(kListMemory, load<uint32_t>(config + kConfigVertexBuffer));
    uint32_t bytes = load<uint32_t>(config + kConfigVertexBytes);
    if (load<uint32_t>(kListMemory) & (kVertexListAlignment - 1)) {
        bytes -= kVertexListAlignment - (load<uint32_t>(kListMemory) & (kVertexListAlignment - 1));
        store<uint32_t>(kListMemory,
                        (load<uint32_t>(kListMemory) + kVertexListAlignment - 1) & ~(kVertexListAlignment - 1));
    }
    if (load<uint32_t>(kSingleBuffer) == 0) bytes >>= 1;   // two frame slots share the buffer
    split_vertex_buffer(config, setup.sizes, bytes);

    const auto size = [&setup](uint32_t list) { return setup.sizes[list]; };
    const uint32_t listRecord = load<uint32_t>(config + kConfigListRecord);
    store<uint32_t>(kDisplayBlock, listRecord);
    for (uint32_t list = 0; list < kListTypes; ++list) {
        store<uint32_t>(kDisplayBlock + kListSizes + 4 * list, size(list));
    }
    call::ta_build_list_mask(size(0), size(1), size(2), size(3), size(4));
    constexpr uint32_t kRecordEnabledLists = 16;
    store<uint32_t>(load<uint32_t>(config + kConfigListRecord) + kRecordEnabledLists, load<uint32_t>(kEnabledLists));
    for (uint32_t list = 0; list < kListTypes; ++list) store<uint32_t>(kUsedWords + 4 * list, 0);
    const uint32_t options = call::ta_pack_list_options(size(0), size(1), size(2), size(3), size(4), 0u);
    setup.options = options;
    call::ta_store_object_buffer_size(options);
    if (load<uint32_t>(kSingleBuffer) == 1) setup.slots = 1;
    call::ta_layout_list_blocks(size(0), size(1), size(2), size(3), size(4), 0u, setup.slots);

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
    for (uint32_t slot = 0; slot < setup.slots; ++slot) {
        store<uint32_t>(kSlotBlockTable + 4 * slot, kSlotBlocks + kSlotBlockBytes * slot);
    }
    call::kmiCopyDummyGlobalData(setup.slots);
    for (uint32_t word = 0; word < kListTypes; ++word) {
        const uint32_t entry = load<uint32_t>(kCurrentBlockPointer) + 4 * word;
        store<uint32_t>(entry, load<uint32_t>(entry) + 4 * load<uint32_t>(kUsedWords + 4 * word));
    }
}

// Direct mode: one slot, filled straight away; the list mask and codes come from the list record's flag bits.
void set_up_direct_lists(uint32_t config, ListSetup& setup) {
    store<uint32_t>(kWordAA8C, 1);
    store<uint32_t>(kAlwaysStartLists, 1);
    store<uint32_t>(kCurrentSlot, load<uint32_t>(kFillingSlot));
    store<int32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), kSlotFilling);
    store<uint32_t>(kListEndPending, 0);
    store<uint32_t>(kRenderStartPending, 1);

    uint32_t flags[kListTypes];
    constexpr uint32_t kRecordListFlags = 16;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        const uint32_t record = load<uint32_t>(config + kConfigListRecord);
        flags[list] = load<uint32_t>(record + kRecordListFlags) & (1u << list);
    }
    const auto flag = [&flags](uint32_t list) { return flags[list]; };
    call::ta_build_list_mask(flag(0), flag(1), flag(2), flag(3), flag(4));
    const uint32_t options = call::ta_pack_list_options(flag(0), flag(1), flag(2), flag(3), flag(4), 1u);
    setup.options = options;
    call::ta_store_object_buffer_size(options);
}

}  // namespace

// ta_init_device: brings the tile accelerator up from the configuration block `config` (see the top of the file).
// Returns 3 when the texture memory left is below the display block's minimum, tex_alloc_bank_pair's error, or
// ta_reinitialise's result.
int32_t ta_init_device(uint32_t config) {
    ListSetup setup;
    call::gfx_init_hardware_config();
    call::ta_reset_state();
    store<uint32_t>(kDisplayBlock + kInitState, 0);
    const uint32_t clear = flag_bit(config, kFlagClearFrames);
    const uint32_t targetValue = flag_bit(config, kFlagBit5) ^ 1;
    const uint32_t custom = flag_bit(config, kFlagCustomHeight);
    store<uint32_t>(kWordAA8C, flag_bit(config, kFlagBit20) ^ 1);
    call::ta_set_frame_geometry(kGeometryFormat, custom,
              load<uint32_t>(config + kConfigHeight));
    if (load<uint32_t>(config + kConfigFlags) & kFlagDirect)
        set_up_direct_lists(config, setup);
    else
        set_up_buffered_lists(config, setup);

    // Texture memory: what is left after the reserved area (rounded up to 8) and the display's extra words.
    const uint32_t display = kDisplayBlock;
    store<uint32_t>(display + kTextureReserve, load<uint32_t>(config + kConfigTextureReserve));
    if (load<uint32_t>(display + kTextureReserve) & 7) {
        store<uint32_t>(display + kTextureReserve, (load<uint32_t>(display + kTextureReserve) + 7) & ~7u);
    }
    store<uint32_t>(display + kTextureBytes,
                    (load<uint32_t>(kTextureMemory) - 4 * load<uint32_t>(display + kTextureReserve) -
                     2 * load<uint32_t>(display + kTextureExtra)) >>
                        1);
    const bool largeTextures = call::kamui_config_lookup(kHwOptionTable, kHwOptionKey, 0) == 1;
    const uint32_t limit = largeTextures ? kLargeTextureLimit : kSmallTextureLimit;
    if (load<uint32_t>(display + kTextureBytes) > limit) store<uint32_t>(display + kTextureBytes, limit);
    const uint32_t textureBytes = load<uint32_t>(display + kTextureBytes);
    if (textureBytes < load<uint32_t>(display + kTextureMinimum)) return kErrorTextureMemory;
    // The allocator records the address of the first word as the block's owner, so the pair stays in game memory.
    const GuestFrame banks(140);
    const uint32_t error = static_cast<uint32_t>(call::tex_alloc_bank_pair(textureBytes, banks[56], banks[60]));
    if (error != 0) return static_cast<int32_t>(error);
    store<uint32_t>(kBufferBytes, load<uint32_t>(display + kTextureBytes));
    call::ta_set_list_options(StackWord{~custom & setup.options});
    if (load<uint32_t>(config + kConfigFlags) & kFlagDirect) store<uint32_t>(kListEndPending, 1);

    const auto listRecord = [config] { return load<uint32_t>(config + kConfigListRecord); };
    store<uint32_t>(listRecord(), kCurrentBlock);
    store<uint32_t>(listRecord() + 4, kListRecordWord4);
    store<uint32_t>(listRecord() + 8, kListCursors);
    store<uint32_t>(listRecord() + 12, kSlotBlockTable);
    store<uint32_t>(display + kCustomHeight, custom);
    store<uint32_t>(kHoldBase, custom);
    // The two frame buffer requests (surface, second, height, clear) and the render target arguments.
    const auto surface = [config](uint32_t index) {
        return load<uint32_t>(load<uint32_t>(config + kConfigSurfaces) + 4 * index);
    };
    store<uint32_t>(display + kFrameRequests, surface(0));
    store<uint32_t>(display + kFrameRequests + 4, load<uint32_t>(config + kConfigSecond));
    store<uint32_t>(display + kFrameRequests + 8, load<uint32_t>(config + kConfigHeight));
    store<uint32_t>(display + kFrameRequests + 12, clear);
    store<uint32_t>(display + kFrameRequests + 16, surface(1));
    store<uint32_t>(display + kFrameRequests + 20, load<uint32_t>(config + kConfigSecond));
    store<uint32_t>(display + kFrameRequests + 24, load<uint32_t>(config + kConfigHeight));
    store<uint32_t>(display + kFrameRequests + 28, clear);
    store<uint32_t>(display + kFrameRequests + 32, surface(0));
    store<uint32_t>(display + kFrameRequests + 36, surface(1));
    store<uint32_t>(display + kTargetWord, targetValue);
    store<uint32_t>(kTaInitState, kTaInitialised);
    return call::ta_reinitialise(load<uint32_t>(display + kInitState));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0504E0, ta_init_device, game::gfx::ta_init_device)
