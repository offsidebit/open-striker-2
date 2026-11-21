// Per-slot asset loading: the callback that makes the assets of one group resident.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// asset_slot_update @0C0EC33C: callback the slot service runs for slot `group`. Loads the group's file through the
// asset loader, then walks its 20-byte entries (up to the terminating entry) and binds every asset that is not yet
// resident, retrying once after releasing the model handles; entries with an extra record also get their palette
// uploaded. Returns the result of the load, or of the last failed or successful bind (negative on failure).
// The group table and entry layout are the ones used by the group helpers in asset_groups.cpp.
int32_t asset_slot_update(uint32_t group) {
    constexpr uint32_t kGroupTable = 0x0C199188, kGroupStride = 12;
    constexpr uint32_t kGroupModeWord = 0, kGroupFile = 4, kGroupEntriesPointer = 8;
    constexpr uint32_t kEntryStride = 20, kEntryEndMarker = 255;
    constexpr uint32_t kEntryIndex = 4, kEntryOffset = 8, kEntryExtra = 12, kEntryExtraData = 16;
    constexpr uint32_t kExtraHeaderA = 4, kExtraHeaderB = 8;
    constexpr uint32_t kBindBase = 0x0C2D8268;            // word passed to the loader and to every bind
    constexpr uint32_t kSetMode = 0x0C114E72, kAssetLoad = 0x0C122F6C, kLookupIndex = 0x0C123D88;
    constexpr uint32_t kBindIndex = 0x0C123E7A, kReleaseHandles = 0x0C0A85F0, kUploadPalette = 0x0C114E7A;
    constexpr uint32_t kFrameBytes = 28 + 12;             // six saved registers, the return address and locals
    GuestFrame frame(kFrameBytes);

    const uint32_t record = kGroupTable + group * kGroupStride;
    call_game<void>(kSetMode, load<uint32_t>(record + kGroupModeWord));
    int32_t result = static_cast<int32_t>(
        call_game<uint32_t>(kAssetLoad, load<uint32_t>(record + kGroupFile), load<uint32_t>(kBindBase)));
    if (result < 0) return result;

    const uint32_t entries = load<uint32_t>(record + kGroupEntriesPointer);
    for (uint32_t i = 0; load<uint32_t>(entries + i * kEntryStride) != kEntryEndMarker; ++i) {
        const uint32_t entry = entries + i * kEntryStride;
        const auto asset_index = [&]() {
            return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(entry + kEntryIndex)));
        };
        const auto bind = [&]() {
            const uint32_t extra = load<uint32_t>(entry + kEntryExtra) != 0 ? entry + kEntryExtraData : 0u;
            return static_cast<int32_t>(call_game<uint32_t>(
                kBindIndex, asset_index(), load<uint32_t>(entry + kEntryOffset), load<uint32_t>(kBindBase), extra));
        };

        // Entries whose first word is non-zero are skipped; the others are bound unless already resident.
        const bool unbound = load<uint32_t>(entry) == 0 &&
                             (call_game<uint32_t>(kLookupIndex, asset_index()) & 0xFFFF) == 0;
        if (unbound) {
            result = bind();
            if (result < 0) {
                call_game<void>(kReleaseHandles);
                result = bind();
                if (result < 0) return result;
            }
        }
        if (load<uint32_t>(entry + kEntryExtra) != 0) {
            const uint32_t extra = load<uint32_t>(entry + kEntryExtra);
            call_game<void>(kUploadPalette, load<uint32_t>(entry + kEntryExtraData) << 4,
                            load<uint32_t>(extra + kExtraHeaderA), load<uint32_t>(extra + kExtraHeaderB));
        }
    }
    return result;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0EC33C, asset_slot_update, game::engine::asset_slot_update)
