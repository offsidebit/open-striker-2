// The GD file system's disc device object: a table of methods the file system calls through the pointer words
// 0C18A508 (the current device, set by the default selection) and 0C18A4F8 (the file system's context block).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kCurrentDevice = 0x0C18A508;      // word: the current disc device object (0 when none)
constexpr uint32_t kDefaultDevice = 0x0C1299C4;      // the default device object
constexpr uint32_t kFileSystemSlot = 0x0C18A4F8;     // word: the file system's device object
constexpr uint32_t kMethodInit = 12;                 // device method +12 (takes the device on the stack)
constexpr uint32_t kMethodChangeDirectory = 32;      // default device: gdfs_change_directory_by_path(path, table)
constexpr uint32_t kMethodStatus = 32;               // file system's device: (address of the word to fill in)

}  // namespace

// gd_dev_select_default_and_call_0c @0C021D74 (the target of gd_fs_init_thunk): makes the default device current and
// calls its method +12 with the device pushed as the fifth argument; r14 holds the address of the current-device
// word during the call. The four arguments go through to the method (file_ctx_init).
uint32_t gd_select_default_device_and_init(uint32_t maxOpenFiles, uint32_t block, uint32_t nodeValue, uint32_t node) {
    constexpr uint32_t kReturn = 0x0C021D88;   // after the jsr and its delay slot
    GuestFrame saved(8);   // r14 and pr
    LentRegister slot(14, kCurrentDevice);
    store<uint32_t>(kCurrentDevice, kDefaultDevice);
    const uint32_t method = load<uint32_t>(kDefaultDevice + kMethodInit);
    PushedWords device{kDefaultDevice};
    return call_game_returning_to<uint32_t>(kReturn, method, maxOpenFiles, block, nodeValue, node);
}

// gd_dev_call_20 @0C021DDA: a tail jump to the current device's method +32, which makes the directory at `path`
// (looked up from the directory table `table`, 0 for the current one) current; 0 when there is no device.
uint32_t gd_current_device_change_directory(uint32_t path, uint32_t table) {
    const uint32_t device = load<uint32_t>(kCurrentDevice);
    if (device == 0) return 0;
    return tail_call_game<uint32_t>(load<uint32_t>(device + kMethodChangeDirectory), path, table);
}

// gdfs_device_get_status_word @0C020DE4: calls method +32 of the file system's device (the table behind its +12
// word) with the address of a stack word; returns the word it filled in, or -1 when the call returns 0.
uint32_t gdfs_device_status_word() {
    constexpr uint32_t kReturn = 0x0C020DF4;
    GuestFrame frame(12);   // pr and two words, the first the output
    const uint32_t table = load<uint32_t>(load<uint32_t>(kFileSystemSlot) + kMethodInit);
    const uint32_t result = call_game_returning_to<uint32_t>(kReturn, load<uint32_t>(table + kMethodStatus), frame[0]);
    if (result == 0) return static_cast<uint32_t>(-1);
    return load<uint32_t>(frame[0]);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C021D74, gd_dev_select_default_and_call_0c, game::sdk::gd_select_default_device_and_init)
VS2_GAME_FUNCTION(0x0C021DDA, gd_dev_call_20, game::sdk::gd_current_device_change_directory)
VS2_GAME_FUNCTION(0x0C020DE4, gdfs_device_get_status_word, game::sdk::gdfs_device_status_word)
