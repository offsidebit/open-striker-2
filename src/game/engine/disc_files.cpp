#include "engine/disc_files.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "abi.h"
#include "dc.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kSectorBytes = 2048;
constexpr uint32_t kSessionStart = 45000;                  // the data session's first sector
constexpr uint32_t kVolumeDescriptor = kSessionStart + 16;
constexpr int32_t kErrorClosed = -10, kErrorUnaligned = -14, kErrorNotReading = -32, kErrorFormat = -5;
constexpr int32_t kStatusNone = 0, kStatusDone = 1, kStatusReading = 2;

struct Entry {
    uint32_t sector = 0, bytes = 0;
};
struct OpenFile {
    Entry entry;
    int32_t status = kStatusNone;
    bool open = false;
};

std::unordered_map<std::string, Entry> g_directory;
std::array<OpenFile, 8> g_files;      // the game holds one at a time
uint32_t g_pending = 0;               // the handle whose read the game has not seen finish

OpenFile* file_of(uint32_t handle) {
    if (handle == 0 || handle > g_files.size() || !g_files[handle - 1].open) return nullptr;
    return &g_files[handle - 1];
}

uint32_t little_endian(const uint8_t* bytes) {
    uint32_t value;
    std::memcpy(&value, bytes, 4);
    return value;
}

void poll() {
    if (OpenFile* file = file_of(g_pending)) file->status = kStatusDone;
    g_pending = 0;
}

// The files of an ISO 9660 directory, without their version numbers.
void read_directory(uint32_t sector, uint32_t bytes) {
    std::vector<uint8_t> records((bytes + kSectorBytes - 1) / kSectorBytes * kSectorBytes);
    if (!disc_read(sector, static_cast<uint32_t>(records.size() / kSectorBytes), records.data())) return;
    constexpr uint32_t kSector = 2, kSize = 10, kFlags = 25, kNameLength = 32, kName = 33, kDirectoryFlag = 2;
    for (size_t at = 0; at + kName < records.size();) {
        const uint8_t* record = &records[at];
        const uint32_t length = record[0];
        if (length == 0) {      // records do not cross sectors
            at = (at / kSectorBytes + 1) * kSectorBytes;
            continue;
        }
        if (at + length > records.size() || kName + record[kNameLength] > length) break;
        std::string name(reinterpret_cast<const char*>(record + kName), record[kNameLength]);
        name.resize(std::min(name.size(), name.find(';')));
        if ((record[kFlags] & kDirectoryFlag) == 0)
            g_directory.emplace(std::move(name), Entry{little_endian(record + kSector), little_endian(record + kSize)});
        at += length;
    }
}

std::string text_at(uint32_t address) {
    std::string text;
    while (const uint8_t c = load<uint8_t>(address++)) text += static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
    return text;
}

}  // namespace

int32_t disc_mount(uint32_t, uint32_t, uint32_t, uint32_t) {
    constexpr int16_t kVblankEvent = 2304;
    constexpr uint32_t kVblankHandler = 0x0C020444, kPriority = 80;
    static bool polledAtVblank = false;
    if (!polledAtVblank) call::irq_enable_source(kVblankEvent, kVblankHandler, kPriority, 0u);
    polledAtVblank = true;
    if (!g_directory.empty()) return 0;
    std::array<uint8_t, kSectorBytes> volume;
    if (!disc_read(kVolumeDescriptor, 1, volume.data()) || std::memcmp(&volume[1], "CD001", 5) != 0) return kErrorFormat;
    constexpr uint32_t kRootRecord = 156;
    read_directory(little_endian(&volume[kRootRecord + 2]), little_endian(&volume[kRootRecord + 10]));
    return g_directory.empty() ? kErrorFormat : 0;
}

int32_t disc_change_directory(uint32_t) { return 0; }
void disc_vblank(uint32_t) { poll(); }

uint32_t disc_open(uint32_t name, uint32_t) {
    const auto found = g_directory.find(text_at(name));
    if (found == g_directory.end()) return 0;
    for (uint32_t i = 0; i < g_files.size(); ++i) {
        if (g_files[i].open) continue;
        g_files[i] = {found->second, kStatusNone, true};
        return i + 1;
    }
    return 0;
}

void disc_close(uint32_t handle) {
    OpenFile* const file = file_of(handle);
    if (file == nullptr) return;
    disc_stop(handle);
    file->open = false;
}

int32_t disc_file_size(uint32_t handle, uint32_t& bytes) {
    const OpenFile* const file = file_of(handle);
    if (file == nullptr) return 0;
    bytes = file->entry.bytes;
    return 1;
}

int32_t disc_read_file(uint32_t handle, uint32_t sectors, uint32_t address) {
    constexpr uint32_t kAlignmentMask = 31;
    OpenFile* const file = file_of(handle);
    if (file == nullptr) return kErrorClosed;
    if (g_pending != 0) return 0;
    if ((address & kAlignmentMask) != 0) return kErrorUnaligned;
    const uint32_t count = std::min(sectors, (file->entry.bytes + kSectorBytes - 1) / kSectorBytes);
    if (count == 0) {
        file->status = kStatusDone;
        return 0;
    }
    disc_read_to_memory(file->entry.sector, count, address);
    file->status = kStatusReading;
    g_pending = handle;
    return static_cast<int32_t>(count);
}

int32_t disc_file_status(uint32_t handle) {
    const OpenFile* const file = file_of(handle);
    return file == nullptr ? kErrorClosed : file->status;
}

int32_t disc_file_flag(uint32_t) { return 0; }

int32_t disc_wait(uint32_t handle) {
    poll();
    const int32_t status = disc_file_status(handle);
    return status == kStatusDone ? 0 : status == kStatusNone ? kErrorNotReading : status;
}

int32_t disc_stop(uint32_t handle) {
    OpenFile* const file = file_of(handle);
    if (file == nullptr) return kErrorClosed;
    if (g_pending == handle) g_pending = 0;
    file->status = kStatusNone;
    return 0;
}

uint32_t disc_pending_file() { return g_pending; }

// The drive has a disc and is idle (6 would be an open lid).
uint32_t disc_drive_status() { return 1; }

void disc_shut_down() {
    g_pending = 0;
    for (OpenFile& file : g_files) file = {};
}

}  // namespace vs2::game::engine

VS2_DEVICE_FUNCTION(0x0C020786, gd_fs_init_thunk, game::engine::disc_mount)
VS2_DEVICE_FUNCTION(0x0C021538, gd_dev_call_20_arg2_zero_thunk, game::engine::disc_change_directory)
VS2_DEVICE_FUNCTION(0x0C020444, gdfs_server_step, game::engine::disc_vblank)
VS2_DEVICE_FUNCTION(0x0C021E32, gd_dev_call_3c, game::engine::disc_open)
VS2_DEVICE_FUNCTION(0x0C021550, gdFsClose, game::engine::disc_close)
VS2_DEVICE_FUNCTION(0x0C021588, file_get_buf, game::engine::disc_file_size)
VS2_DEVICE_FUNCTION(0x0C0217E0, file_read_start_aligned, game::engine::disc_read_file)
VS2_DEVICE_FUNCTION(0x0C021B00, file_get_status, game::engine::disc_file_status)
VS2_DEVICE_FUNCTION(0x0C021C5C, file_get_count, game::engine::disc_file_flag)
VS2_DEVICE_FUNCTION(0x0C02144C, gdFsWaitCompleteReq, game::engine::disc_wait)
VS2_DEVICE_FUNCTION(0x0C021B2E, gdfs_start_request_with_timer_and_wait, game::engine::disc_stop)
VS2_DEVICE_FUNCTION(0x0C021E78, gd_dev_call_30, game::engine::disc_pending_file)
VS2_DEVICE_FUNCTION(0x0C021EE8, gd_dev_call_54, game::engine::disc_drive_status)
VS2_DEVICE_FUNCTION(0x0C021DA6, gd_dev_call_14_and_clear_current, game::engine::disc_shut_down)
