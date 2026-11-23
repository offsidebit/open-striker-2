// asset_load: reads one asset file from the disc into memory, retrying failed
// reads and reporting a fatal error once retries run out.
//
// The asset table installed by asset_load_table holds, per asset id, the word
// handed to the disc device's open function. A load opens the file, reads its
// size, keeps the CPU cache coherent with the DMA target, starts a
// sector-aligned read and waits for it - plainly, or through the loading
// animation (asset_wait_with_loading_anim, still generated: it polls the read status), as the
// loader's wait mode word selects.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kAssetNameTable = 0x0C36232C;  // word: address of the per-asset word table
constexpr uint32_t kAssetCount = 0x0C362330;      // word: number of entries in that table
constexpr uint32_t kWaitMode = 0x0C1AA854;        // word: how asset_load waits (see WaitMode)

// The loader's wait modes. Any other value is the asset id of the animation sprite to show.
constexpr int32_t kWaitAnimateLargeFiles = 0;   // animate (default sprite) only for files above kLargeFileBytes
constexpr int32_t kWaitAnimate = -1;            // always animate with the default sprite
constexpr int32_t kWaitPlain = -2;              // never animate
constexpr uint32_t kLargeFileBytes = 0x7FC00;

constexpr uint32_t kDeviceOpen = 0x0C021E32;       // gd_dev_call_3c: device open(name, 0) -> handle or 0
constexpr uint32_t kDeviceCall30 = 0x0C021E78;     // device function +0x30 (reads no argument) -> handle or 0
constexpr uint32_t kFileGetSize = 0x0C021588;      // file_get_buf(handle, &size): the handle's word +12
constexpr uint32_t kCachePurge = 0x0C022670;       // mem_cache_purge(address, blocks)
constexpr uint32_t kCacheInvalidate = 0x0C02264A;  // mem_cache_invalidate(address, blocks)
constexpr uint32_t kReadStart = 0x0C0217E0;        // file_read_start_aligned(handle, sectors, destination)
constexpr uint32_t kWaitComplete = 0x0C02144C;     // gdFsWaitCompleteReq(handle)
constexpr uint32_t kWaitAnimated =
    0x0C1230EC;     // asset_wait_with_loading_anim(handle, mode): wait while drawing the animation
constexpr uint32_t kFileClose = 0x0C021550;        // gdFsClose(handle)
constexpr uint32_t kFileAbort = 0x0C021B2E;        // 0C021B2E(handle)
constexpr uint32_t kFatalError = 0x0C10D9EC;       // fatal_error(a, b)

constexpr uint32_t kCacheLineShift = 5;            // 32-byte cache blocks
constexpr uint32_t kCacheLineMask = ~31u;
constexpr uint32_t kPurgeBlocks = 128;
constexpr uint32_t kSectorBytes = 2048;
constexpr uint32_t kSectorShift = 11;

// Results and fatal error codes.
constexpr uint32_t kBadAssetId = 0xBF000002;
constexpr uint32_t kErrorOpen = 112, kErrorNoSize = 113, kErrorShortRead = 115, kErrorWait = 116;
constexpr uint32_t kFatalLoad = 117;
constexpr int32_t kQuietRetries = 5;

// The original reports its pr register to fatal_error, i.e. the return address of its last call in the failure
// path: after gdFsClose when the device had a file to abort, after the device query otherwise.
constexpr uint32_t kReturnAfterClose = 0x0C1230A8;
constexpr uint32_t kReturnAfterQuery = 0x0C123096;

}  // namespace

// Loads asset `id` to `destination`. Returns 0 once loaded, or kBadAssetId for an id beyond the table. A failed
// attempt is never returned: it is retried, silently five times, then with two fatal_error reports before every
// further retry.
uint32_t asset_load(int32_t id, uint32_t destination) {
    GuestFrame frame(32);              // five saved registers, the return address and three local words
    const uint32_t size_slot = frame[0];  // the file size, then the size rounded up to whole sectors
    const int32_t mode = load<int32_t>(kWaitMode);
    if (id >= load<int32_t>(kAssetCount)) return kBadAssetId;
    const uint32_t name = load<uint32_t>(load<uint32_t>(kAssetNameTable) + 4 * static_cast<uint32_t>(id));

    for (int32_t failures = 0;;) {
        uint32_t error;
        const uint32_t handle = call_game<uint32_t>(kDeviceOpen, name, 0u);
        if (handle == 0) {
            error = kErrorOpen;
        } else {
            // The size slot is only written when the request is ready; otherwise the stale word is tested.
            call_game<uint32_t>(kFileGetSize, handle, size_slot);
            if (load<uint32_t>(size_slot) == 0) {
                error = kErrorNoSize;
            } else {
                call_game<void>(kCachePurge, (load<uint32_t>(size_slot) + destination + 31) & kCacheLineMask,
                                kPurgeBlocks);
                const uint32_t rounded = (load<uint32_t>(size_slot) + kSectorBytes - 1) & ~(kSectorBytes - 1);
                store<uint32_t>(size_slot, rounded);
                call_game<void>(kCacheInvalidate, destination, rounded >> kCacheLineShift);
                const uint32_t sectors = load<uint32_t>(size_slot) >> kSectorShift;
                if (call_game<uint32_t>(kReadStart, handle, sectors, destination) != sectors) {
                    error = kErrorShortRead;
                } else {
                    bool plain = mode == kWaitPlain;
                    if (mode == kWaitAnimateLargeFiles) plain = load<uint32_t>(size_slot) <= kLargeFileBytes;
                    const uint32_t result = plain ? call_game<uint32_t>(kWaitComplete, handle)
                                                  : call_game<uint32_t>(kWaitAnimated, handle, mode);
                    if (result == 0) {
                        call_game<uint32_t>(kFileClose, handle);
                        call_game<void>(kCacheInvalidate, destination, load<uint32_t>(size_slot) >> kCacheLineShift);
                        return result;
                    }
                    error = kErrorWait;
                }
            }
        }

        // Close whatever file the device still holds, then retry. (The original calls the device query with
        // stale argument registers; its target, device function +0x30 at 0C020D4A, reads none.)
        const uint32_t pending = call_game<uint32_t>(kDeviceCall30);
        if (pending != 0) {
            call_game<uint32_t>(kFileAbort, pending);
            call_game<uint32_t>(kFileClose, pending);
        }
        if (++failures > kQuietRetries) {
            call_game<void>(kFatalError, pending != 0 ? kReturnAfterClose : kReturnAfterQuery, kFatalLoad);
            call_game<void>(kFatalError, kFatalLoad, error);
        }
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C122F6C, asset_load, game::engine::asset_load)
