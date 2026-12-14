// Scene set-up entry points of the Kamui graphics library (libninja km*): fog table, V-sync callback, background
// plane, and the dummy global parameters Kamui writes at the start of every display list.
#include "abi.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::sdk {

// kmSetFogTable: hands the 128-entry fog table to the library's implementation (0C04ADD0, which writes it to the
// PVR's FOG_TABLE) and returns its status.
int32_t km_set_fog_table(uint32_t table) {
    constexpr uint32_t kSetFogTableImpl = 0x0C04ADD0;   // kmSetFogTable_alt(table)
    return tail_call_game<int32_t>(kSetFogTableImpl, table);
}

// kmSetVSyncCallback: installs `callback` (called with `argument`) as entry 1 of the callback table in the Kamui
// state block (sys_table_entry_set_masked). The library calls util_return_one first and ignores it. Returns 0.
int32_t km_set_vsync_callback(uint32_t callback, uint32_t argument) {
    constexpr uint32_t kReturnOne = 0x0C05AB60;         // util_return_one()
    constexpr uint32_t kKamuiState = 0x0C18B0C8;        // pointer to the Kamui state block
    constexpr uint32_t kSetTableEntry = 0x0C049C82;  // sys_table_entry_set_masked(table, index, function, argument)
    constexpr uint32_t kVSyncEntry = 1;
    constexpr uint32_t kFrameBytes = 12;  // pr and the two spilled arguments
    GuestFrame frame(kFrameBytes);
    // The library keeps both arguments in its frame across the calls; the words stay below the callees' frames.
    store<uint32_t>(frame[0], callback);
    store<uint32_t>(frame[4], argument);
    call_game(kReturnOne);
    call_game(kSetTableEntry, load<uint32_t>(kKamuiState), kVSyncEntry, callback, argument);
    return 0;
}

// kmSetBackGroundPlane: builds the background polygon from `vertices` with the builder for `vertexType` (a table of
// one routine per vertex type at 0C18ADBC; ta_set_background_polygon is the first), then clears the low 20 bits of
// the first word of the background polygon block (0C23A700). Returns the builder's status.
int32_t km_set_background_plane(uint32_t vertices, uint32_t vertexType) {
    constexpr uint32_t kBuilders = 0x0C18ADBC;
    constexpr uint32_t kBackgroundPolygon = 0x0C23A700, kKeepHighBits = 0xFFF00000;
    constexpr uint32_t kFrameBytes = 8;  // pr and the spilled vertex type
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], vertexType);  // stored by the library and never read back
    const int32_t status = call_game<int32_t>(load<uint32_t>(kBuilders + 4 * vertexType), vertices);
    store<uint32_t>(kBackgroundPolygon, load<uint32_t>(kBackgroundPolygon) & kKeepHighBits);
    return status;
}

// kmiCopyDummyGlobalData: starts every enabled display list (bit per list type in 0C23AAC4) of each of the
// `slotCount` frame slots with a dummy global parameter: the 32-byte polygon header at 0C12B500 (a polygon of list
// type 0), with the list type patched into its parameter control word, copied with sq_copy_words to the list's
// write pointer in each slot's five-word block (0C20F3A8, 20 bytes per slot). The list's used-word count (0C20F404)
// is then set to the header's eight words. In single-buffer mode the list sent straight to the FIFO (0C23AA7C =
// 32 + list type) gets no header.
void kmi_copy_dummy_global_data(uint32_t slotCount) {
    constexpr uint32_t kDummyHeader = 0x0C12B500, kHeaderBytes = 32, kHeaderWords = 8;
    constexpr uint32_t kEnabledLists = 0x0C23AAC4;
    constexpr uint32_t kSingleBuffer = 0x0C23A9A0, kDirectList = 0x0C23AA7C, kDirectListBase = 32;
    constexpr uint32_t kSlotBlocks = 0x0C20F3A8, kSlotBlockBytes = 20;
    constexpr uint32_t kUsedWords = 0x0C20F404;
    constexpr uint32_t kListTypes = 5;
    constexpr uint32_t kGlobalParameter = 0x80000000, kListTypeShift = 24;  // parameter control word
    constexpr uint32_t kCopyWords = 0x0C058A3E;  // sq_copy_words(destination, source, bytes)
    // The original's loop heads, one per list type (its five loops are unrolled).
    constexpr uint32_t kLoopHeads[kListTypes] = {0x0C050E48, 0x0C050E84, 0x0C050EC0, 0x0C050EFE, 0x0C050F3A};
    // The original's frame: seven saved registers and pr (32 bytes), the slot counter (+0) and the header (+4).
    constexpr uint32_t kFrameBytes = 68, kHeaderOffset = 4;
    GuestFrame frame(kFrameBytes);
    const uint32_t header = frame[kHeaderOffset];
    for (uint32_t word = 0; word < kHeaderWords; ++word) {
        store<uint32_t>(header + 4 * word, load<uint32_t>(kDummyHeader + 4 * word));
    }
    for (uint32_t list = 0; list < kListTypes; ++list) {
        if ((load<uint32_t>(kEnabledLists) & (1u << list)) == 0) continue;
        // The template already is the opaque list's header (list type 0).
        if (list != 0) store<uint32_t>(header, kGlobalParameter | list << kListTypeShift);
        if (load<uint32_t>(kSingleBuffer) != 0 && load<uint32_t>(kDirectList) == kDirectListBase + list) continue;
        for (uint32_t slot = 0; slot < slotCount; ++slot) {
            const uint32_t writePointer = load<uint32_t>(kSlotBlocks + kSlotBlockBytes * slot + 4 * list);
            if (ta_native_enabled() && ta_ram_list(writePointer)) {
                const TaHeader native{load<uint32_t>(header), load<uint32_t>(header + 4), load<uint32_t>(header + 8),
                                      load<uint32_t>(header + 12), false, {}};
                ta_native_static_header(ta_list_destination(writePointer), native);
            } else {
                call_game(kCopyWords, writePointer, header, kHeaderBytes);
            }
            if (slot + 1 < slotCount) loop_back_edge(kLoopHeads[list]);
        }
        store<uint32_t>(kUsedWords + 4 * list, kHeaderWords);
    }
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C028150, kmSetFogTable, game::sdk::km_set_fog_table)
VS2_GAME_FUNCTION(0x0C049D1A, kmSetVSyncCallback, game::sdk::km_set_vsync_callback)
VS2_GAME_FUNCTION(0x0C04B020, kmSetBackGroundPlane, game::sdk::km_set_background_plane)
VS2_GAME_FUNCTION(0x0C050DE0, kmiCopyDummyGlobalData, game::sdk::kmi_copy_dummy_global_data)
