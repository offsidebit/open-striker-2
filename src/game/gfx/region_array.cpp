// The tile accelerator's region array: for every screen tile, a control word and the pointers to the tile's five
// object lists (opaque, opaque modifier, translucent, translucent modifier, punch-through), copied into video memory
// before a frame is rendered. In multi-pass mode each tile gets two or four entries that split the lists over
// several passes.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kListCount = 5;
constexpr uint32_t kOpaque = 0, kOpaqueModifier = 1, kTranslucent = 2, kTranslucentModifier = 3, kPunchThrough = 4;
constexpr uint32_t kEntryWords = 1 + kListCount;   // control word, then one pointer per list
constexpr uint32_t kEntryBytes = 4 * kEntryWords;
constexpr uint32_t kEmptyList = 0x80000000;        // list pointer bit 31: the tile has no objects in this list

// Region control word.
constexpr uint32_t kLastRegion = 0x80000000;
constexpr uint32_t kKeepDepth = 0x40000000;        // the pass does not clear the depth buffer
constexpr uint32_t kPresort = 0x20000000;
constexpr uint32_t kFlushAccumulate = 0x10000000;
constexpr uint32_t kTileFieldMask = 0x3F;
constexpr uint32_t kTileXShift = 2, kTileYShift = 8;

using Lists = uint32_t[kListCount];

// Stores one region entry (control word and the five list pointers) at `entry` in the frame.
void put_entry(uint32_t entry, uint32_t control, const Lists& lists) {
    store<uint32_t>(entry, control);
    for (uint32_t list = 0; list < kListCount; ++list) store<uint32_t>(entry + 4 + 4 * list, lists[list]);
}

}  // namespace

// Builds the region array of buffer `parity` for a `width` x `height` tile frame and copies it to video memory, at
// `arrayIndex` array lengths past the parity's region base. Two stack arguments: the parity, and the tile order
// (0: down each column, x = index / height; 1: along each row, x = index % width; any other value keeps the
// first tile position for every entry - x from `arrayIndex`, y whatever the frame word held, as in the original).
// The tile registers are programmed first unless 0C23A868 is set.
//
// Each tile's list pointers point at its block in the object list buffer, the lists laid out one after the other
// with their block sizes (size codes at 0C23AB0C, words per code at 0C18B0D0); a list whose size code is 0 is
// marked empty, and so are all lists of a tile beyond the clip tile (0C23A828, 0C23A82C) when clipping is on
// (0C23A824 == 1). The punch-through pointer may repeat the translucent one (0C18B0E0) and the two modifier
// pointers may be made equal (0C23A830, the direction from 0C23A834). With the multi-pass flag (0C23A660 bit 0x20)
// a tile gets two entries - all its lists, then an empty depth-keeping pass - or, with four passes (0C23AAC0),
// four: the opaque, opaque modifier and punch-through lists; the dummy translucent object (built behind the
// array); the translucent lists; an empty depth-keeping pass. Bit 0x80 of 0C23A660 puts a dummy object in front of
// the array.
void ta_build_region_array(uint32_t width, uint32_t height, uint32_t arrayIndex) {
    const uint32_t parity = stack_argument(0);
    const uint32_t tileOrder = stack_argument(1);
    constexpr uint32_t kColumnOrder = 0, kRowOrder = 1;

    constexpr uint32_t kTileRegistersHeld = 0x0C23A868;
    constexpr uint32_t kPresortMode = 0x0C23A820;      // 1: every entry is a pre-sort entry
    constexpr uint32_t kPassFlags = 0x0C23A660, kMultiPass = 0x20, kLeadingDummy = 0x80;
    constexpr uint32_t kFourPasses = 0x0C23AAC0;
    constexpr uint32_t kParameterBases = 0x0C23AAC8;   // + 32 * parity: base the dummy object's pointer is relative to
    constexpr uint32_t kBlockSizeCodes = 0x0C23AB0C, kBlockWords = 0x0C18B0D0;
    constexpr uint32_t kTilesX = 0x0C23AAB8, kTilesY = 0x0C23AABC;
    constexpr uint32_t kClipOn = 0x0C23A824, kClipTileX = 0x0C23A828, kClipTileY = 0x0C23A82C;
    constexpr uint32_t kPunchThroughAsTranslucent = 0x0C18B0E0;
    constexpr uint32_t kShareModifier = 0x0C23A830, kModifierFromOpaque = 0x0C23A834;

    constexpr uint32_t kSetTileRegisters = 0x0C058D7C;      // pvr_set_tile_regs(width, height, parity)
    constexpr uint32_t kCreateDummyObject = 0x0C058E82;     // kmiCreateDummyTranslucentObject(address, base)
    constexpr uint32_t kWriteDummyObject = 0x0C058EE8;      // ta_write_dummy_object(offset)
    constexpr uint32_t kWriteVideoMemory = 0x0C058AFC;      // ta_write_fifo_word(offset, source, bytes)

    constexpr uint32_t kFrameBytes = 224;   // seven saved registers, pr and 192 bytes of locals
    constexpr uint32_t kFirstEntry = 168, kSecondEntry = 144, kThirdEntry = 120, kFourthEntry = 96;
    constexpr uint32_t kTileYWord = 16, kDummyObjectWord = 20;
    GuestFrame frame(kFrameBytes);

    const uint32_t presortBit = load<uint32_t>(kPresortMode) == 1 ? kPresort : 0;
    if (load<uint32_t>(kTileRegistersHeld) == 0) call_game(kSetTileRegisters, width, height, parity);
    const uint32_t tiles = multiply_32(width, height);
    const uint32_t arrayBytes = kEntryBytes * tiles;
    const TaBuffers buffers(TaBuffers::kBase + TaBuffers::kBytes * parity);
    uint32_t region = multiply_32(arrayBytes, arrayIndex) + buffers.region_base();

    // In four-pass mode a pre-sorted frame without opaque but with translucent objects starts each tile with the
    // dummy translucent object (built behind four entries per tile) instead of the empty opaque list.
    bool dummyAsOpaque = false, dummyBuilt = false;
    uint32_t dummyObject = 0;
    if ((load<uint32_t>(kPassFlags) & kMultiPass) && load<uint32_t>(kFourPasses) != 0) {
        const uint32_t parameters = load<uint32_t>(kParameterBases + TaBuffers::kBytes * parity);
        dummyBuilt = true;
        dummyObject = call_game<uint32_t>(kCreateDummyObject, buffers.region_base() + 4 * arrayBytes, parameters);
        dummyAsOpaque = load<uint32_t>(kBlockSizeCodes + 4 * kOpaque) == 0 &&
                        load<uint32_t>(kBlockSizeCodes + 4 * kTranslucent) != 0 && presortBit != 0;
    }
    if (load<uint32_t>(kPassFlags) & kLeadingDummy) {
        call_game(kWriteDummyObject, region);
        region += kEntryBytes;
    }

    Lists emptyFlag, blockBytes, listBase;
    for (uint32_t list = 0; list < kListCount; ++list) {
        emptyFlag[list] = load<uint32_t>(kBlockSizeCodes + 4 * list) == 0 ? kEmptyList : 0;
    }
    const auto block_words = [](uint32_t list) {
        return load<uint32_t>(kBlockWords + 4 * load<uint32_t>(kBlockSizeCodes + 4 * list));
    };
    for (uint32_t list = 0; list < kListCount; ++list) blockBytes[list] = block_words(list) << 2;
    listBase[0] = buffers.list_base();
    for (uint32_t list = 1; list < kListCount; ++list) {
        listBase[list] = (multiply_32(tiles, block_words(list - 1)) << 2) + listBase[list - 1];
    }

    uint32_t tileX = arrayIndex, tileY = 0;
    for (uint32_t index = 0; index < tiles; ++index) {
        if (tileOrder == kColumnOrder) {
            tileX = game_udiv(index, load<uint32_t>(kTilesY));
            tileY = game_umod(index, load<uint32_t>(kTilesY));
        } else if (tileOrder == kRowOrder) {
            tileX = game_umod(index, load<uint32_t>(kTilesX));
            tileY = game_udiv(index, load<uint32_t>(kTilesX));
        } else {
            // The original keeps the row in a frame word that only the two orders above write: here it reads
            // whatever the word held.
            tileY = load<uint32_t>(frame[kTileYWord]);
        }
        uint32_t clipped = 0;
        if (load<uint32_t>(kClipOn) == 1) {
            if (load<uint32_t>(kClipTileX) < tileX) {
                clipped = kEmptyList;
            } else if (load<uint32_t>(kClipTileY) < tileY) {
                clipped = kEmptyList;
            }
        }
        const uint32_t tile = multiply_32(tileY, load<uint32_t>(kTilesX)) + tileX;
        const uint32_t control = (index == tiles - 1 ? kLastRegion : 0) |
                                 ((tileY & kTileFieldMask) << kTileYShift) |
                                 ((tileX & kTileFieldMask) << kTileXShift) | presortBit;
        Lists lists;
        const auto pointer = [&](uint32_t list) {
            return (multiply_32(tile, blockBytes[list]) + listBase[list]) | emptyFlag[list] | clipped;
        };
        for (uint32_t list = kOpaque; list < kPunchThrough; ++list) lists[list] = pointer(list);
        lists[kPunchThrough] = load<uint32_t>(kPunchThroughAsTranslucent) != 0 ? lists[kTranslucent]
                                                                                : pointer(kPunchThrough);
        if (load<uint32_t>(kShareModifier) != 0) {
            if (load<uint32_t>(kModifierFromOpaque) == 1) {
                lists[kTranslucentModifier] = lists[kOpaqueModifier];
            } else {
                lists[kOpaqueModifier] = lists[kTranslucentModifier];
            }
        }

        if (!(load<uint32_t>(kPassFlags) & kMultiPass)) {
            put_entry(frame[kFirstEntry], control, lists);
            call_game(kWriteVideoMemory, region + kEntryBytes * index, frame[kFirstEntry], kEntryBytes);
        } else if (load<uint32_t>(kFourPasses) == 0) {
            const uint32_t entries = region + 2 * kEntryBytes * index;
            const Lists none = {kEmptyList, kEmptyList, kEmptyList, kEmptyList, kEmptyList};
            put_entry(frame[kFirstEntry], (control & ~kLastRegion & ~kKeepDepth) | kFlushAccumulate, lists);
            put_entry(frame[kSecondEntry], (control | kKeepDepth) & ~kFlushAccumulate, none);
            call_game(kWriteVideoMemory, entries, frame[kFirstEntry], kEntryBytes);
            call_game(kWriteVideoMemory, entries + kEntryBytes, frame[kSecondEntry], kEntryBytes);
        } else {
            const uint32_t entries = region + 4 * kEntryBytes * index;
            // Like the tile row, the dummy object lives in a frame word; when the setup above did not build it (the
            // pass flags changed since), the original reads whatever that word held.
            if (!dummyBuilt) dummyObject = load<uint32_t>(frame[kDummyObjectWord]);
            const uint32_t passControl = (control & ~kLastRegion) | kKeepDepth | kFlushAccumulate;
            const Lists first = {dummyAsOpaque ? dummyObject : lists[kOpaque], lists[kOpaqueModifier], kEmptyList,
                                 kEmptyList, lists[kPunchThrough]};
            const Lists second = {kEmptyList, kEmptyList, dummyObject, kEmptyList, kEmptyList};
            const Lists third = {kEmptyList, kEmptyList, lists[kTranslucent], lists[kTranslucentModifier], kEmptyList};
            const Lists none = {kEmptyList, kEmptyList, kEmptyList, kEmptyList, kEmptyList};
            put_entry(frame[kFirstEntry], (control & ~kLastRegion & ~kKeepDepth) | kFlushAccumulate, first);
            put_entry(frame[kSecondEntry], passControl & ~kPresort, second);
            put_entry(frame[kThirdEntry], passControl, third);
            put_entry(frame[kFourthEntry], (control | kKeepDepth) & ~kFlushAccumulate, none);
            call_game(kWriteVideoMemory, entries, frame[kFirstEntry], kEntryBytes);
            call_game(kWriteVideoMemory, entries + kEntryBytes, frame[kSecondEntry], kEntryBytes);
            call_game(kWriteVideoMemory, entries + 2 * kEntryBytes, frame[kThirdEntry], kEntryBytes);
            call_game(kWriteVideoMemory, entries + 3 * kEntryBytes, frame[kFourthEntry], kEntryBytes);
        }
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C058F60, ta_build_region_array, game::gfx::ta_build_region_array)
