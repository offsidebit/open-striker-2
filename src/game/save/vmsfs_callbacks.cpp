// Katana SDK (libshinobi) memory card file system helpers: running a drive's completion callback, and the work
// area's mode for a card's block count.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kDrives = 0x0C1B2550;        // 128-byte drive records
constexpr uint32_t kDriveBytes = 128;
constexpr uint32_t kDriveCallback = 116;        // word: completion callback, or 0
constexpr uint32_t kDriveCallbackArgument = 124;
constexpr uint32_t kNoCallbackResult = 116;     // what the original leaves in r0 without a callback

constexpr uint32_t kWorkPointer = 0x0C1B4964;   // word: the file system's work area
constexpr uint32_t kWorkMode = 4;               // word in the work area
constexpr int32_t kUnknownSize = -256;

}  // namespace

// vmsfs_c_execcallback: when drive `drive` has a completion callback, continues into it (a tail call) with the
// drive in r4, the caller's r5/r6 left as they are and the callback's argument in r7, and returns its result;
// otherwise returns 116 (the offset the original left in r0).
uint32_t vmsfs_exec_callback(uint32_t drive, uint32_t second, uint32_t third) {
    const uint32_t record = kDrives + drive * kDriveBytes;
    if (load<uint32_t>(record + kDriveCallback) == 0) return kNoCallbackResult;
    const uint32_t callback = load<uint32_t>(record + kDriveCallback);
    return tail_call_game<uint32_t>(callback, drive, second, third, load<uint32_t>(record + kDriveCallbackArgument));
}

// vmsfs_init_work_new: sets the work area's mode for a card of `blocks` user blocks (15 -> 0, 33 -> 1, 65 -> 2,
// 122 -> 3) and returns 0; any other size returns -256 and changes nothing. The work pointer is read either way.
int32_t vmsfs_init_work_mode(uint32_t blocks) {
    const uint32_t work = load<uint32_t>(kWorkPointer);
    uint32_t mode;
    switch (blocks) {
    case 15: mode = 0; break;
    case 33: mode = 1; break;
    case 65: mode = 2; break;
    case 122: mode = 3; break;
    default: return kUnknownSize;
    }
    store<uint32_t>(work + kWorkMode, mode);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C032B58, vmsfs_c_execcallback, game::save::vmsfs_exec_callback)
VS2_GAME_FUNCTION(0x0C032EBC, vmsfs_init_work_new, game::save::vmsfs_init_work_mode)
