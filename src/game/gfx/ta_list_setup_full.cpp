// The tile accelerator's full list set-up (ta_reinitialise's state 1, and gfx_init_frame_buffers_and_builtin_texture
// at start-up): records the four list sizes in the display block 0C20F31C, builds the list mask and options, lays
// out the lists of each frame slot, sets the frame geometry, allocates the object buffer, sets the list options and
// points the frame slots' list blocks and the caller's context at the result.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDisplayBlock = 0x0C20F31C;
constexpr uint32_t kBlockConfig = 0, kBlockSizes = 4, kBlockListFlags = 24, kBlockHeight = 36, kBlockState = 84;
constexpr uint32_t kBlockBufferBytes = 88, kBlockReserved = 96, kBlockBufferBase = 100;
constexpr uint32_t kStateFull = 1;

constexpr uint32_t kDefaultTable = 0x0C12B4C0;       // four words copied into the frame (not used afterwards)
constexpr uint32_t kPassFlags = 0x0C23A660, kOpaquePad = 0x40, kOpaquePadWords = 32;
constexpr uint32_t kTaInitState = 0x0C18AD44, kTaInitialised = 0x80000000;
constexpr uint32_t kPendingStep = 0x100, kPendingDone = 0xB00;
constexpr uint32_t kAlwaysStartLists = 0x0C18AD48;
constexpr uint32_t kEnabledLists = 0x0C23AAC4;
constexpr uint32_t kUsedWords = 0x0C20F404;          // words already used in each list
constexpr uint32_t kSingleBuffer = 0x0C23A9A0;
constexpr uint32_t kBufferBytes = 0x0C23AAB4;
constexpr uint32_t kFrameBuffers = 0x0C20F3FC;
constexpr uint32_t kListSizes = 0x0C23A6C8;
constexpr uint32_t kSlotBlocks = 0x0C20F3A8;         // 5-word blocks, one per frame slot
constexpr uint32_t kCurrentBlock = 0x0C20F3D0, kCurrentBlockCopy = 0x0C20F3E4;
constexpr uint32_t kListCursors = 0x0C20F384;        // four words
constexpr uint32_t kSlotBlocksPointer = 0x0C20F394, kCurrentBlockPointer = 0x0C20F398;
constexpr uint32_t kSlotBlockTable = 0x0C20F3A0;     // one pointer per slot
constexpr uint32_t kListRecordWord4 = 0x0C18AC04;
constexpr uint32_t kVideoMemoryEnd = 0x00200000, kMinimumBlocks = 0x10000;
constexpr uint32_t kGeometryFormat = 255;
constexpr uint32_t kListHeaderWords = 16;            // taken off each non-empty list size
constexpr uint32_t kLayoutExtra = 160;
constexpr uint32_t kListTypes = 4;

constexpr uint32_t kBuildListMask = 0x0C050AF0;      // ta_build_list_mask(four sizes, [fifth])
constexpr uint32_t kPackListOptions = 0x0C050C36;    // ta_pack_list_options(four sizes, [fifth, size mode])
constexpr uint32_t kStoreObjectBufferSize = 0x0C050F64;
constexpr uint32_t kLayoutListBlocks = 0x0C051058;   // ta_layout_list_blocks(four sizes, [fifth, size, slots])
constexpr uint32_t kSetGeometry = 0x0C04AB40;        // ta_set_frame_geometry(format, custom, height)
constexpr uint32_t kAllocBankPair = 0x0C054F40;      // tex_alloc_bank_pair(bytes, first, second) -> 0 or error
constexpr uint32_t kSetListOptions = 0x0C059686;     // ta_set_list_options(four sizes, [packed, 0])
constexpr uint32_t kCopyDummyGlobalData = 0x0C050DE0;   // kmiCopyDummyGlobalData(slots)
constexpr uint32_t kReinitialise = 0x0C051300;       // ta_reinitialise(state)

uint32_t block(uint32_t field) { return load<uint32_t>(kDisplayBlock + field); }
void set_block(uint32_t field, uint32_t value) { store<uint32_t>(kDisplayBlock + field, value); }

}  // namespace

// gfx_ta_list_setup_full(context, opaque, opaqueModifier, translucent, [translucentModifier]): the four sizes in
// words (the opaque one padded by 32 when pass flag 0x40 is set). While the tile accelerator is not initialised,
// each call adds 0x100 to its state word and at the 11th re-runs ta_reinitialise(1) instead (its result returned,
// else 0). Returns 0, or the error of the list layout or of the object buffer allocation. The original keeps seven
// registers and pr over 48 bytes of locals: the sizes at +0/+4/+80 (the stack argument's own slot, which it
// overwrites), the mask at +8, the packed options at +12, the default table at +16 and the size copies at +32.
uint32_t gfx_ta_list_setup_full(uint32_t context, uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent) {
    const uint32_t fifthSlot = g_cpu.r[15];   // the stack argument
    GuestFrame frame(80);
    store<uint32_t>(frame[0], opaqueModifier);
    store<uint32_t>(frame[4], translucent);
    for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(frame[16 + 4 * i], load<uint32_t>(kDefaultTable + 4 * i));
    set_block(kBlockState, kStateFull);
    if (load<uint32_t>(kPassFlags) & kOpaquePad) opaque += kOpaquePadWords;
    set_block(kBlockConfig, context);
    set_block(kBlockSizes, opaque);
    set_block(kBlockSizes + 4, load<uint32_t>(frame[0]));
    set_block(kBlockSizes + 8, load<uint32_t>(frame[4]));
    set_block(kBlockSizes + 12, load<uint32_t>(fifthSlot));
    if (load<uint32_t>(kTaInitState) != kTaInitialised) {
        const uint32_t state = load<uint32_t>(kTaInitState) | kPendingStep;
        store<uint32_t>(kTaInitState, state);
        if (state != kPendingDone) return 0;
        store<uint32_t>(kTaInitState, kTaInitialised);
        return call_game<uint32_t>(kReinitialise, block(kBlockState));
    }

    {
        PushedWords fifth({0u});
        store<uint32_t>(frame[8], call_game<uint32_t>(kBuildListMask, opaque, load<uint32_t>(frame[0]),
                                                       load<uint32_t>(frame[4]), load<uint32_t>(fifthSlot)));
    }
    store<uint32_t>(context + 16, load<uint32_t>(kEnabledLists));
    store<uint32_t>(kAlwaysStartLists, 0u);
    for (uint32_t i = 0; i < kListTypes; ++i) {
        loop_back_edge(0x0C04FDC0);
        store<uint32_t>(kUsedWords + 4 * i, 0u);
    }
    const uint32_t second = load<uint32_t>(frame[0]);
    uint32_t packed;
    {
        PushedWords options({0u, 0u});
        packed = call_game<uint32_t>(kPackListOptions, opaque, second, load<uint32_t>(frame[4]),
                                     load<uint32_t>(fifthSlot));
    }
    store<uint32_t>(frame[12], packed);
    call_game(kStoreObjectBufferSize, packed);

    uint32_t total = opaque + second + load<uint32_t>(frame[4]) + load<uint32_t>(fifthSlot);
    const uint32_t copies = frame[32];
    store<uint32_t>(copies, opaque);
    store<uint32_t>(copies + 4, second);
    store<uint32_t>(copies + 8, load<uint32_t>(frame[4]));
    store<uint32_t>(copies + 12, load<uint32_t>(fifthSlot));
    const uint32_t layoutSize = (load<uint32_t>(frame[8]) << 3) + total + kLayoutExtra;
    for (uint32_t i = 0; i < 4; ++i) {
        if (i != 0) loop_back_edge(0x0C04FE2C);
        const uint32_t copy = copies + 4 * i;
        if (load<uint32_t>(copy) != 0) store<uint32_t>(copy, load<uint32_t>(copy) - kListHeaderWords);
    }
    for (uint32_t i = 0; i < 4; ++i) set_block(kBlockSizes + 4 * i, load<uint32_t>(copies + 4 * i));
    store<uint32_t>(frame[0], load<uint32_t>(copies));
    store<uint32_t>(frame[4], load<uint32_t>(copies + 4));
    store<uint32_t>(frame[8], load<uint32_t>(copies + 8));
    store<uint32_t>(fifthSlot, load<uint32_t>(copies + 12));
    const uint32_t slots = load<int32_t>(kSingleBuffer) == 1 ? 1 : 2;
    uint32_t error;
    {
        PushedWords stacked({slots, layoutSize, 0u});
        error = call_game<uint32_t>(kLayoutListBlocks, load<uint32_t>(frame[0]), load<uint32_t>(frame[4]),
                                    load<uint32_t>(frame[8]), load<uint32_t>(fifthSlot));
    }
    if (error != 0) return error;

    call_game(kSetGeometry, kGeometryFormat, block(kBlockListFlags), block(kBlockHeight));
    if (total < kMinimumBlocks) total = kMinimumBlocks;
    set_block(kBlockBufferBytes, (total << 2) + block(kBlockBufferBase));
    const uint32_t available = kVideoMemoryEnd - block(kBlockReserved);
    if (block(kBlockBufferBytes) > available) set_block(kBlockBufferBytes, available);
    error = call_game<uint32_t>(kAllocBankPair, block(kBlockBufferBytes), kFrameBuffers, kFrameBuffers + 4);
    if (error != 0) return error;
    store<uint32_t>(kBufferBytes, block(kBlockBufferBytes));
    {
        PushedWords options({0u, ~block(kBlockListFlags) & load<uint32_t>(frame[12])});
        call_game(kSetListOptions, load<uint32_t>(kListSizes) >> 7, load<uint32_t>(kListSizes + 4) >> 7,
                  load<uint32_t>(kListSizes + 8) >> 7, load<uint32_t>(kListSizes + 12) >> 7);
    }

    for (uint32_t i = 0; i < kListTypes; ++i) store<uint32_t>(kCurrentBlock + 4 * i, load<uint32_t>(kSlotBlocks + 4 * i));
    for (uint32_t i = 0; i < kListTypes; ++i) {
        loop_back_edge(0x0C04FFC0);
        store<uint32_t>(kCurrentBlockCopy + 4 * i, load<uint32_t>(kCurrentBlock + 4 * i));
    }
    for (uint32_t i = 0; i < kListTypes; ++i) store<uint32_t>(kListCursors + 4 * i, 0u);
    store<uint32_t>(kSlotBlocksPointer, kSlotBlocks);
    store<uint32_t>(kCurrentBlockPointer, kCurrentBlock);
    for (uint32_t i = 0;;) {
        store<uint32_t>(kSlotBlockTable + 4 * i, kSlotBlocks + 20 * i);
        if (++i >= slots) break;
        loop_back_edge(0x0C04FFEA);
    }
    call_game(kCopyDummyGlobalData, slots);
    for (uint32_t i = 0; i < kListTypes; ++i) {
        loop_back_edge(0x0C04FFFE);
        const uint32_t cursor = load<uint32_t>(kCurrentBlockPointer) + 4 * i;
        store<uint32_t>(cursor, load<uint32_t>(cursor) + (load<uint32_t>(kUsedWords + 4 * i) << 2));
    }
    store<uint32_t>(context, kCurrentBlock);
    store<uint32_t>(context + 4, kListRecordWord4);
    store<uint32_t>(context + 8, kListCursors);
    store<uint32_t>(context + 12, kSlotBlockTable);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04FCEE, gfx_ta_list_setup_full, game::gfx::gfx_ta_list_setup_full)
