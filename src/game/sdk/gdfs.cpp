// The GD-ROM file system of the Katana SDK (libshinobi gdFs*): reading a little-endian directory field and closing
// a file handle.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

// A gdFs file handle.
class GdFsHandle : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int16_t in_use() const { return load<int16_t>(at(76)); }          // nonzero while the handle is open
    void set_in_use(int16_t v) const { store<int16_t>(at(76), v); }
    int16_t status() const { return load<int16_t>(at(80)); }          // request status (file_get_status reads it)
};

}  // namespace

// gdFsGetLE4: the unaligned little-endian 32-bit word at `bytes` (ISO 9660 stores its directory numbers in both byte
// orders; the library reads the little-endian copy byte by byte).
uint32_t gd_fs_get_le4(uint32_t bytes) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < 4; ++i) value |= static_cast<uint32_t>(load<uint8_t>(bytes + i)) << (8 * i);
    return value;
}

// gdFsClose: closes a file handle. A request still in progress (status 2, 3 or 4) is stopped first (0C021B2E, which
// times the stop with the SH-4 timer; most likely gdFsReqStop); then the handle is marked free. A null or already
// closed handle is left alone.
void gd_fs_close(uint32_t handle) {
    constexpr uint32_t kStopRequest = 0x0C021B2E;   // (handle)
    constexpr int16_t kFirstBusyStatus = 2, kLastBusyStatus = 4;
    constexpr uint32_t kFrameBytes = 8;             // r14 and pr
    GuestFrame frame(kFrameBytes);
    if (handle == 0) return;
    const GdFsHandle file(handle);
    if (file.in_use() == 0) return;
    const int16_t status = file.status();
    if (status >= kFirstBusyStatus && status <= kLastBusyStatus) call_game(kStopRequest, handle);
    file.set_in_use(0);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C020114, gdFsGetLE4, game::sdk::gd_fs_get_le4)
VS2_GAME_FUNCTION(0x0C021550, gdFsClose, game::sdk::gd_fs_close)
