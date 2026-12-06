// The state of a memory card drive: resetting it when its port stops answering, identifying the card that was
// inserted (raw mode and alternate mode), and stopping the hot-plug handling once every slot is idle.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kInvokeSlotHook = 0x0C032B7E;  // vmu_invoke_slot_hook(slot, word B, steps done, steps total)
constexpr uint32_t kGetMediaInfo = 0x0C0324E8;    // vmu_entry_get_media_info(drive, header) -> < 0 on error
constexpr uint32_t kCheckHeader = 0x0C03659C;     // vmu_check_slot_valid(drive record) -> < 0 when invalid
constexpr uint32_t kReadPortBlocks = 0x0C03EF06;  // io_port_read_blocks(drive, block, buffer) -> < 0 on error
constexpr uint32_t kReadSystemArea = 0x0C03629E;  // vmu_read_drive_blocks_dispatch(drive): continues the mount
constexpr uint32_t kSlotFlag = 0x0C032C38;        // vmu_get_slot_flag(slot): nonzero while the slot is busy

constexpr uint32_t kSlotRecords = 0x0C1B2550, kSlotRecordShift = 7;
constexpr uint32_t kSlotWordB = 8;
constexpr uint32_t kKindProbeSteps = 68;  // kind table word: progress steps of identifying a card

// Drive header words: the media information's word at +28 is copied to +48.
constexpr uint32_t kHeaderSourceWord = 28, kHeaderCopiedWord = 48;

constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorBadHeader = -125;

DriveRecord drive_record(uint32_t drive) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

// Counts one progress step and reports it to the slot's hook (the slot record's address kept in `recordWord`).
void report_step(uint32_t drive_index, const DriveRecord& drive, uint32_t recordWord) {
    store<uint32_t>(recordWord, kSlotRecords + (drive_index << kSlotRecordShift));
    const uint32_t done = drive.steps_done();
    const uint32_t total = drive.steps_total();
    drive.set_steps_done(done + 1);
    call_game<uint32_t>(kInvokeSlotHook, drive_index, load<uint32_t>(load<uint32_t>(recordWord) + kSlotWordB), done,
                        total);
}

}  // namespace

// vmu_slot_entry_flag_check: forgets the card of an enabled drive: clears its mounted and state bytes (+8..+12) and
// its kind word. Returns 0, or -255 when the drive is not enabled.
int32_t vmu_reset_drive_state(uint32_t drive_index) {
    const DriveRecord drive = drive_record(drive_index);
    if (drive.enabled() == 0) return kErrorNoDrive;
    drive.set_state_byte(9, 0);
    drive.set_mounted(0);
    drive.set_state_byte(10, 0);
    drive.set_state_byte(11, 0);
    drive.set_state_byte(12, 0);
    store<uint32_t>(drive.address() + 4, 0);  // the kind
    return 0;
}

// vmu_slot_dispatch_read_blocks: identifies the card in `drive_index` without mounting its file system: points the
// drive at its header, reports a progress step, reads the media information (failure: not mounted, -255) and
// checks it (-125), then reads block 0 into 0C1BAA74 (-255 on failure). Returns a code for the drive's kind:
// 15, 33, 65 or 122 for kinds 0..3, -125 for any other.
int32_t vmu_identify_card(uint32_t drive_index) {
    constexpr uint32_t kBlockZeroBuffer = 0x0C1BAA74;
    GuestFrame frame(20);  // three saved registers, pr and the hook record address
    const DriveRecord drive = drive_record(drive_index);
    const int32_t headerOffset = static_cast<int16_t>(multiply_s16(kDriveHeaderBytes, drive_index));
    drive.set_header(kDriveHeaders + static_cast<uint32_t>(headerOffset));
    drive.set_steps_done(1);
    const int32_t kindOffset = static_cast<int16_t>(drive.kind() * kKindEntryBytes);
    drive.set_steps_total(load<uint32_t>(kKindTable + kKindProbeSteps + static_cast<uint32_t>(kindOffset)));
    report_step(drive_index, drive, frame[0]);
    if (call_game<int32_t>(kGetMediaInfo, drive_index, drive.header()) < 0) {
        drive.set_state_byte(9, 0);
        drive.set_mounted(0);
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kCheckHeader, drive.address()) < 0) return kErrorBadHeader;
    const uint32_t header = drive.header();
    store<uint32_t>(header + kHeaderCopiedWord, load<uint32_t>(header + kHeaderSourceWord));
    if (call_game<int32_t>(kReadPortBlocks, drive_index, 0u, kBlockZeroBuffer) < 0) return kErrorNoDrive;
    drive.set_state_byte(9, 1);
    drive.set_state_byte(10, 0);
    drive.set_state_byte(11, 0);
    drive.set_state_byte(12, 0);
    switch (drive.kind()) {
    case 0: return 15;
    case 1: return 33;
    case 2: return 65;
    case 3: return 122;
    default: return kErrorBadHeader;
    }
}

// vmu_invoke_slot_hook_tail: the mount of the alternate mode (see vmu_slot_dispatch): the drive must be enabled
// (-255); the progress restarts at 1 of the kind's mount steps and one step is reported to the slot's hook, then the
// mount continues by reading the system area (a tail call, whose result is returned).
int32_t vmu_mount_alternate(uint32_t drive_index) {
    const DriveRecord drive = drive_record(drive_index);
    {
        GuestFrame frame(16);  // two saved registers, pr and the hook record address
        if (drive.enabled() == 0) return kErrorNoDrive;
        drive.set_steps_done(1);
        const int32_t kindOffset = static_cast<int16_t>(drive.kind() * kKindEntryBytes);
        drive.set_steps_total(load<uint32_t>(kKindTable + kKindMountSteps + static_cast<uint32_t>(kindOffset)));
        report_step(drive_index, drive, frame[0]);
    }
    return tail_call_game<int32_t>(kReadSystemArea, drive_index);
}

// vmu_reset_hotplug_state_and_stop_tasks: clears the hot-plug word 0C18A584 and the port table word
// (util_store_word_idx(*0C129AF0, 0)), clears the 1 KB save work block, and tail-calls save_init_work_tables_helper.
void vmu_reset_hotplug_state_and_stop_tasks() {
    constexpr uint32_t kHotplugWord = 0x0C18A584;
    constexpr uint32_t kPortTableIndex = 0x0C129AF0;
    constexpr uint32_t kStoreWordIndexed = 0x0C031786;  // util_store_word_idx(index, value)
    constexpr uint32_t kClearWorkBlock = 0x0C032898;    // save_clear_1024_block()
    constexpr uint32_t kInitWorkTables = 0x0C0331A8;    // save_init_work_tables_helper()
    store<uint32_t>(kHotplugWord, 0);
    {
        GuestFrame frame(4);  // pr
        call_game(kStoreWordIndexed, load<uint32_t>(kPortTableIndex), 0u);
        call_game(kClearWorkBlock);
    }
    tail_call_game(kInitWorkTables);
}

// vmu_shutdown_if_all_slots_idle: -1 when any of the eight slots is busy (vmu_get_slot_flag), else continues into
// vmu_reset_hotplug_state_and_stop_tasks (the original branches into it; here a tail call).
int32_t vmu_shutdown_if_all_slots_idle() {
    constexpr uint32_t kSlotCount = 8;
    constexpr uint32_t kResetHotplug = 0x0C02284C;
    {
        GuestFrame frame(16);  // three saved registers and pr
        for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
            if (slot != 0) loop_back_edge(0x0C022878);
            if (call_game<int32_t>(kSlotFlag, slot) != 0) return -1;
        }
    }
    loop_back_edge(kResetHotplug);
    return tail_call_game<int32_t>(kResetHotplug);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0334D0, vmu_slot_entry_flag_check, game::save::vmu_reset_drive_state)
VS2_GAME_FUNCTION(0x0C033356, vmu_slot_dispatch_read_blocks, game::save::vmu_identify_card)
VS2_GAME_FUNCTION(0x0C033432, vmu_invoke_slot_hook_tail, game::save::vmu_mount_alternate)
VS2_GAME_FUNCTION(0x0C02284C, vmu_reset_hotplug_state_and_stop_tasks, game::save::vmu_reset_hotplug_state_and_stop_tasks)
VS2_GAME_FUNCTION(0x0C02286A, vmu_shutdown_if_all_slots_idle, game::save::vmu_shutdown_if_all_slots_idle)
