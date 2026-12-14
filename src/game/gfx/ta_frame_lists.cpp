// Queueing the frame's tile-accelerator lists when the frame is flushed: each of the five polygon lists (opaque,
// opaque modifier, translucent, translucent modifier, punch-through) is closed with an end-of-list word, its start
// and length are recorded for ta_start_slot_lists in the [list][slot] tables at 0C23A9DC / 0C23AA2C, and a list
// that has outgrown its area makes every list an empty one (a polygon header and the end-of-list word) and calls
// the overflow callback. All list writes go through sq_copy_words.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kListCount = 5;
constexpr uint32_t kListAddresses = 0x0C20F398;   // pointer to the five lists' write addresses
constexpr uint32_t kListSources = 0x0C23A9DC;     // [list][slot] words: where the list's block starts
constexpr uint32_t kListLengths = 0x0C23AA2C;     // [list][slot] words: its length in bytes
constexpr uint32_t kListTableBytes = 16;          // four frame slots per list
constexpr uint32_t kEnabledLists = 0x0C23AAC4;    // bit per list in use
constexpr uint32_t kPeakLengths = 0x0C23AB90;     // largest length seen per list
constexpr uint32_t kListCapacity = 0x0C23AB20;    // the lists' area sizes in bytes (ta_layout_list_blocks)
constexpr uint32_t kEndOfList = 0x0C12B264;       // a zero word: the TA's end-of-list control word
constexpr uint32_t kCopyWords = 0x0C058A3E;       // sq_copy_words(destination, source, bytes)
constexpr uint32_t kParameterBytes = 32;          // one TA parameter
constexpr uint32_t kWordBytes = 4;
constexpr uint32_t kListTypeKeep = 0xF0FFFFFF;    // the header's list-type field is bits 24..27
constexpr uint32_t kListTypeShift = 24;

bool list_enabled(uint32_t list) { return (load<uint32_t>(kEnabledLists) & (1u << list)) != 0; }

// The word holding the list's write address.
uint32_t write_address_word(uint32_t list) { return load<uint32_t>(kListAddresses) + 4 * list; }

// The list's entries in the start and length tables for the current frame slot.
struct ListWords {
    uint32_t source, length;
};

// Records how far the list was written (bytes from its start, rounded toward zero to whole words), writes the
// end-of-list word at its write address and moves the address past that parameter. With native submission a list
// built in RAM gets the end of list as a value instead (the DMA applies it where the word would have been).
void close_list(uint32_t list, ListWords words) {
    const int32_t written =
        static_cast<int32_t>(load<uint32_t>(write_address_word(list)) - load<uint32_t>(words.source));
    store<uint32_t>(words.length, static_cast<uint32_t>(written / 4) << 2);
    const uint32_t at = load<uint32_t>(write_address_word(list));
    if (ta_native_enabled() && ta_ram_list(at))
        ta_native_run_end_of_list(ta_list_destination(at));
    else
        call_game(kCopyWords, at, kEndOfList, kWordBytes);
    const uint32_t address = write_address_word(list);
    store<uint32_t>(address, load<uint32_t>(address) + kParameterBytes);
}

// Keeps the largest length seen for the list and tells whether the list has outgrown its area (unsigned).
bool record_peak_and_check_overflow(uint32_t list, ListWords words) {
    const uint32_t peak = kPeakLengths + 4 * list;
    if (load<uint32_t>(words.length) > load<uint32_t>(peak)) store<uint32_t>(peak, load<uint32_t>(words.length));
    return load<uint32_t>(words.length) > load<uint32_t>(kListCapacity + 4 * list);
}

// Makes the list an empty one: the polygon header block `header` with the list's type, then the end-of-list word,
// at the list's start; its length becomes one parameter.
void reset_list(uint32_t list, ListWords words, uint32_t header) {
    store<uint32_t>(header, (load<uint32_t>(header) & kListTypeKeep) | (list << kListTypeShift));
    call_game(kCopyWords, load<uint32_t>(words.source), header, kParameterBytes);
    call_game(kCopyWords, load<uint32_t>(words.source) + kParameterBytes, kEndOfList, kWordBytes);
    store<uint32_t>(words.length, kParameterBytes);
}

}  // namespace

// The list-closing step of gfx_flush_frame. With the opaque-dummy flag (0x40 of 0C23A660), opaque and translucent
// block sizes and pre-sort mode all set it first adds kmiSetOpaqueDummy's object. The current frame slot's start
// entries are filled from the active list block; then, in double-buffer mode, every enabled list is closed, the
// disabled ones get length 0, and the first enabled list over its area resets all enabled lists and calls the
// overflow callback (0C0579E8, kind 2). In single-buffer mode the list sent straight to the FIFO (number at
// 0C23AA80) is skipped when the direct mode bit 0x20 of 0C23AA7C is set - an overflow then also zeroes the
// disabled and direct lists - and when that list was left empty its header (with its type) is sent to the TA FIFO
// through the store queue; without the bit, after the TA DMA check, all five lists are closed. Finally the word at
// 0C18AB78 is cleared, the slot parity at 0C18AB74 flips and ta_select_list_block selects the block for it.
// Returns 0.
int32_t ta_queue_frame_lists() {
    constexpr uint32_t kHeaderTemplate = 0x0C12B26C;    // 32-byte polygon header of an empty list
    constexpr uint32_t kHeaderWords = 8;
    constexpr uint32_t kPassFlags = 0x0C23A660, kOpaqueDummy = 0x40;
    constexpr uint32_t kBlockSizeCodes = 0x0C23AB0C;    // per list; +0 opaque, +8 translucent
    constexpr uint32_t kTranslucentBlockSize = kBlockSizeCodes + 8;
    constexpr uint32_t kPresortMode = 0x0C23A820;
    constexpr uint32_t kSetOpaqueDummy = 0x0C04B8A0;    // kmiSetOpaqueDummy
    constexpr uint32_t kFillingSlot = 0x0C23A9B8;       // the frame slot whose lists were written
    constexpr uint32_t kActiveBlock = 0x0C20F394;       // pointer to the selected 5-word list block
    constexpr uint32_t kSingleBuffer = 0x0C23A9A0;
    constexpr uint32_t kDirectMode = 0x0C23AA7C, kDirectModeBit = 0x20;
    constexpr uint32_t kDirectList = 0x0C23AA80;        // number of the list sent straight to the FIFO
    constexpr uint32_t kCheckDmaIdle = 0x0C0501BC;      // 13 while the TA DMA is busy, else 0 (result unused)
    // Calls the callback at 0C23A8CC with the kind: the SDK's default 0C04A0B4 (border colour by kind) or the
    // game's 0C026AE0 / 0C026B70 registered by gfx_set_fn_pair; none of them reads more than the kind.
    constexpr uint32_t kOverflowCallback = 0x0C0579E8;
    constexpr int32_t kOverflowKind = 2;
    constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;
    constexpr uint32_t kTaFifoArea = 16;                // QACR value for the TA FIFO (area 4)
    constexpr uint32_t kListTypeBits = 7;
    constexpr uint32_t kQueueAddressMask = 0x03FFFFFF, kStoreQueueArea = 0xE0000000;
    constexpr uint32_t kListStateWord = 0x0C18AB78;     // cleared here (meaning not verified)
    constexpr uint32_t kSlotParity = 0x0C18AB74;
    constexpr uint32_t kSelectListBlock = 0x0C050080;   // ta_select_list_block(parity)
    constexpr uint32_t kFrameBytes = 120;               // r8-r14, pr and 88 bytes of locals
    constexpr uint32_t kHeaderBlock = 16;               // the local copy of the header template

    GuestFrame frame(kFrameBytes);
    const uint32_t header = frame[kHeaderBlock];
    for (uint32_t i = 0; i < kHeaderWords; ++i) {
        store<uint32_t>(header + 4 * i, load<uint32_t>(kHeaderTemplate + 4 * i));
    }
    if ((load<uint32_t>(kPassFlags) & kOpaqueDummy) != 0 && load<uint32_t>(kBlockSizeCodes) != 0 &&
        load<uint32_t>(kTranslucentBlockSize) != 0 && load<uint32_t>(kPresortMode) != 0) {
        call_game(kSetOpaqueDummy);
    }

    const uint32_t slotOffset = load<uint32_t>(kFillingSlot) << 2;
    const auto words = [slotOffset](uint32_t list) {
        return ListWords{kListSources + kListTableBytes * list + slotOffset,
                         kListLengths + kListTableBytes * list + slotOffset};
    };
    for (uint32_t list = 0; list < kListCount; ++list) {
        store<uint32_t>(words(list).source, load<uint32_t>(load<uint32_t>(kActiveBlock) + 4 * list));
    }

    if (load<uint32_t>(kSingleBuffer) == 0) {
        for (uint32_t list = 0; list < kListCount; ++list) {
            if (list_enabled(list)) close_list(list, words(list));
        }
        for (uint32_t list = 0; list < kListCount; ++list) {
            if (!list_enabled(list)) store<uint32_t>(words(list).length, 0);
        }
        for (uint32_t list = 0; list < kListCount; ++list) {
            if (!list_enabled(list) || !record_peak_and_check_overflow(list, words(list))) continue;
            for (uint32_t other = 0; other < kListCount; ++other) {
                if (list_enabled(other)) reset_list(other, words(other), header);
            }
            call_game(kOverflowCallback, kOverflowKind);
            break;
        }
    } else if ((load<uint32_t>(kDirectMode) & kDirectModeBit) != 0) {
        const auto skipped = [](uint32_t list) { return list == load<uint32_t>(kDirectList) || !list_enabled(list); };
        for (uint32_t list = 0; list < kListCount; ++list) {
            if (list == load<uint32_t>(kDirectList)) continue;
            if (!list_enabled(list)) {
                store<uint32_t>(words(list).length, 0);
                continue;
            }
            close_list(list, words(list));
            if (!record_peak_and_check_overflow(list, words(list))) continue;
            for (uint32_t other = 0; other < kListCount; ++other) {
                if (skipped(other))
                    store<uint32_t>(words(other).length, 0);
                else
                    reset_list(other, words(other), header);
            }
            call_game(kOverflowCallback, kOverflowKind);
            break;
        }
        // The original looks the direct list's start up in its local copy of the five start entries; the number
        // is a list number (0..4).
        const uint32_t direct = load<uint32_t>(kDirectList);
        if (load<uint32_t>(write_address_word(direct)) == load<uint32_t>(words(direct).source)) {
            store<uint32_t>(kQueueAreaControl0, kTaFifoArea);
            store<uint32_t>(kQueueAreaControl1, kTaFifoArea);
            const uint32_t listType = (load<uint32_t>(kDirectList) & kListTypeBits) << kListTypeShift;
            store<uint32_t>(header, (load<uint32_t>(header) & kListTypeKeep) | listType);
            const uint32_t target = load<uint32_t>(write_address_word(load<uint32_t>(kDirectList)));
            const uint32_t queue = (target & kQueueAddressMask) | kStoreQueueArea;
            call_game(kCopyWords, queue, header, kParameterBytes);
            const uint32_t destination = ta_queue_destination(queue);
            if (ta_native_enabled() && ta_fifo_destination(destination)) {
                // The header as values (the queue keeps its words, as after the original's flush).
                const TaHeader native{load<uint32_t>(header), load<uint32_t>(header + 4), load<uint32_t>(header + 8),
                                      load<uint32_t>(header + 12), false, {}};
                ta_native_header_direct(native);
            } else {
                mem_pref(queue);
            }
        }
    } else {
        call_game(kCheckDmaIdle);
        for (uint32_t list = 0; list < kListCount; ++list) {
            close_list(list, words(list));
            if (!list_enabled(list)) store<uint32_t>(words(list).length, 0);
            if (!list_enabled(list) || !record_peak_and_check_overflow(list, words(list))) continue;
            for (uint32_t other = 0; other < kListCount; ++other) {
                if (list_enabled(other))
                    reset_list(other, words(other), header);
                else
                    store<uint32_t>(words(other).length, 0);
            }
            call_game(kOverflowCallback, kOverflowKind);
            break;
        }
    }

    store<uint32_t>(kListStateWord, 0);
    const uint32_t parity = (load<uint32_t>(kSlotParity) + 1) & 1;
    store<uint32_t>(kSlotParity, parity);
    call_game(kSelectListBlock, parity);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04C120, ta_queue_frame_lists, game::gfx::ta_queue_frame_lists)
