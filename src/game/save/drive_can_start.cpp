// Whether a card operation can start on a drive: the port is free (io_port_can_start) and its card is mounted.
#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortCanStart = 0x0C03F278;   // io_port_can_start(drive) -> non-zero when the port is free

}  // namespace

// save_io_port_can_start_check @0C033222: 1 when io_port_can_start(drive) agrees and the drive record's mounted
// byte is set, else 0. The original computes the record address (a 16-bit product, muls.w, left in MACL) before
// the call and keeps it in its frame across it.
int32_t drive_can_start(uint32_t drive) {
    GuestFrame frame(8);   // pr and the record address
    store<uint32_t>(frame[4], g_cpu.pr);
    const int16_t offset = static_cast<int16_t>(multiply_s16(drive, kDriveRecordBytes));
    store<uint32_t>(frame[0], kDriveRecords + static_cast<uint32_t>(static_cast<int32_t>(offset)));
    if (call_game<uint32_t>(kPortCanStart, drive) == 0) return 0;
    const DriveRecord record(load<uint32_t>(frame[0]));
    return record.mounted() != 0 ? 1 : 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C033222, save_io_port_can_start_check, game::save::drive_can_start)
