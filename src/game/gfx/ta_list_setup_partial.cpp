// Re-doing the tile accelerator's list set-up for a configuration (ta_reinitialise's state 2): the list mask and
// options from the configuration's flags, the frame geometry, the object buffer in video memory, the list options.
// The set-up is recorded in the display block 0C20F31C.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDisplayBlock = 0x0C20F31C;
constexpr uint32_t kBlockConfig = 0, kBlockListFlags = 24, kBlockHeight = 36, kBlockState = 84;
constexpr uint32_t kBlockBufferBytes = 88, kBlockReserved = 96;
constexpr uint32_t kConfigFlags = 16;
constexpr uint32_t kStatePartial = 2;

constexpr uint32_t kTaInitState = 0x0C18AD44, kTaInitialised = 0x80000000;
constexpr uint32_t kPendingStep = 0x100, kPendingDone = 0xB00;   // retries counted in bits 8..11
constexpr uint32_t kAlwaysStartLists = 0x0C18AD48;
constexpr uint32_t kFillingSlot = 0x0C23A9B8, kCurrentSlot = 0x0C23A9C0, kSlotStates = 0x0C23A9A8;
constexpr uint32_t kRenderStartPending = 0x0C23A9D0, kListEndPending = 0x0C23A868;
constexpr int32_t kSlotFilling = 2;
constexpr uint32_t kBufferBytes = 0x0C23AAB4;
constexpr uint32_t kFrameBuffers = 0x0C20F3FC;
constexpr uint32_t kListSizes = 0x0C23A6C8;          // four words, in 128-byte units after >> 7
constexpr uint32_t kVideoMemoryEnd = 0x00200000;
constexpr uint32_t kGeometryFormat = 255;

constexpr uint32_t kBuildListMask = 0x0C050AF0;      // ta_build_list_mask(four counts, [fifth])
constexpr uint32_t kPackListOptions = 0x0C050C36;    // ta_pack_list_options(four counts, [fifth, size mode])
constexpr uint32_t kStoreObjectBufferSize = 0x0C050F64;   // ta_store_object_buffer_size(packed options)
constexpr uint32_t kSetGeometry = 0x0C04AB40;        // ta_set_frame_geometry(format, custom, height)
constexpr uint32_t kAllocBankPair = 0x0C054F40;      // tex_alloc_bank_pair(bytes, first, second) -> 0 or error
constexpr uint32_t kSetListOptions = 0x0C059686;     // ta_set_list_options(four sizes, [packed, 0])
constexpr uint32_t kReinitialise = 0x0C051300;       // ta_reinitialise(state)

uint32_t block(uint32_t field) { return load<uint32_t>(kDisplayBlock + field); }
void set_block(uint32_t field, uint32_t value) { store<uint32_t>(kDisplayBlock + field, value); }

}  // namespace

// gfx_ta_list_setup_partial: records `config` and `bufferBytes` (state 2). While the tile accelerator is not
// initialised, each call adds 0x100 to its state word; at the 11th it marks it initialised and runs
// ta_reinitialise(2) instead, whose result is returned - before that, the caller's r12 comes back (the original
// returns that register without setting it). Otherwise the frame slot being filled becomes current, the lists are
// laid out from config +16 bits 0..3, the object buffer (at most what is left of the 2 MB below the reserved part)
// is allocated, and the list options are set; returns the allocation's error, 0 when it worked. The original keeps
// six registers, pr and 20 bytes of locals on the stack.
uint32_t gfx_ta_list_setup_partial(uint32_t config, uint32_t bufferBytes) {
    GuestFrame frame(48);
    set_block(kBlockState, kStatePartial);
    set_block(kBlockConfig, config);
    set_block(kBlockBufferBytes, bufferBytes);
    const uint32_t initState = load<uint32_t>(kTaInitState);
    store<uint32_t>(frame[0], initState);
    if (initState != kTaInitialised) {
        const uint32_t state = load<uint32_t>(kTaInitState) | kPendingStep;
        store<uint32_t>(kTaInitState, state);
        if (state != kPendingDone) return g_cpu.r[12];
        store<uint32_t>(kTaInitState, kTaInitialised);
        return call_game<uint32_t>(kReinitialise, block(kBlockState));
    }

    store<uint32_t>(kAlwaysStartLists, 1u);
    store<uint32_t>(kCurrentSlot, load<uint32_t>(kFillingSlot));
    store<int32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), kSlotFilling);
    store<uint32_t>(kListEndPending, 0u);
    store<uint32_t>(kRenderStartPending, 1u);

    // The four list bits of the configuration, kept in the frame (+4 .. +16).
    const uint32_t counts = frame[4];
    store<uint32_t>(counts, load<uint32_t>(config + kConfigFlags) & 1);
    store<uint32_t>(counts + 4, load<uint32_t>(config + kConfigFlags) & 2);
    store<uint32_t>(counts + 8, load<uint32_t>(config + kConfigFlags) & 4);
    store<uint32_t>(counts + 12, load<uint32_t>(config + kConfigFlags) & 8);
    const auto count = [counts](uint32_t i) { return load<uint32_t>(counts + 4 * i); };
    uint32_t packed;
    {
        PushedWords fifth({0u});
        call_game(kBuildListMask, count(0), count(1), count(2), count(3));
        PushedWords options({1u, 0u});
        packed = call_game<uint32_t>(kPackListOptions, count(0), count(1), count(2), count(3));
    }
    call_game(kStoreObjectBufferSize, packed);
    set_block(kBlockBufferBytes, block(kBlockBufferBytes) >> 1);
    call_game(kSetGeometry, kGeometryFormat, block(kBlockListFlags), block(kBlockHeight));

    const uint32_t available = kVideoMemoryEnd - block(kBlockReserved);
    if (block(kBlockBufferBytes) > available) set_block(kBlockBufferBytes, available);
    const uint32_t error =
        call_game<uint32_t>(kAllocBankPair, block(kBlockBufferBytes), kFrameBuffers, kFrameBuffers + 4);
    if (error != 0) return error;
    store<uint32_t>(kBufferBytes, block(kBlockBufferBytes));
    {
        PushedWords options({0u, packed & ~block(kBlockListFlags)});
        call_game(kSetListOptions, load<uint32_t>(kListSizes) >> 7, load<uint32_t>(kListSizes + 4) >> 7,
                  load<uint32_t>(kListSizes + 8) >> 7, load<uint32_t>(kListSizes + 12) >> 7);
    }
    store<uint32_t>(kListEndPending, 1u);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C050200, gfx_ta_list_setup_partial, game::gfx::gfx_ta_list_setup_partial)
