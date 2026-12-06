// The GD file system's exported entry points that nothing in the game calls: the library's function table at
// 0C1299D0 (file_ctx_init, ..., 0C1299D0..0C129A3C) lists them, but no code reads that table. They are kept because
// the table makes them real entry points.
//
// The file system context (the word 0C18A4F8 points at it): +0 the handle count, +12 the device's method table
// (0C12A518), +16 the current directory table, +20 the internal request, +24 the handle table, +28 the request
// being served, +44 the drive's version word, +52 the disc-ready flag, +56/+58 halfword flags. The handles (84
// bytes each) start at context + 4224: the first is the internal request, the others the handle table.
//
// The request starters share one pattern: re-arm the internal request (file_req_setup), mask all interrupts (the
// level saved in the frame), call a device method, and on success record the method's result at +60, status 4 at
// +80 and the request in the context's +28, then call the device's poll method (+64); the level is restored and
// they return 0, or -13 when the request could not be set up or the device refused.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kContextPointer = 0x0C18A4F8;    // word: the file system context
constexpr uint32_t kServerHandlerSlot = 0x0C18A4FC; // word: the server step's interrupt handler id
constexpr uint32_t kTailHandlerSlot = 0x0C18A500;   // word: the second handler's id
constexpr uint32_t kPathTablePointer = 0x0C1AA910;  // word: the path table's current record

// The replay record of the last read started through the path table (0C1AA920..): the mode that started it (1:
// device method +40, otherwise +44), its start sector, sector count and buffer. 0C1AA930 / 0C1AA934 are two
// markers stored in the request's +4.
constexpr uint32_t kReplayMode = 0x0C1AA920, kReplayStart = 0x0C1AA924, kReplayCount = 0x0C1AA928,
                   kReplayBuffer = 0x0C1AA92C, kReplayMarker = 0x0C1AA930, kOtherMarker = 0x0C1AA934;

constexpr uint32_t kRequestSetup = 0x0C0214DE;      // file_req_setup(request, buffer, second, bytes) -> request / 0
constexpr uint32_t kRequestInit = 0x0C020BBE;       // file_req_init(request, buffer, second, bytes) -> request / 0
constexpr uint32_t kSetErrorWord = 0x0C02015C;      // engine_set_context_word_30(code)
constexpr uint32_t kWaitComplete = 0x0C02144C;      // gdFsWaitCompleteReq(request)
constexpr uint32_t kClose = 0x0C021550;             // gdFsClose(handle)
constexpr uint32_t kRemoveCallback = 0x0C022368;    // util_cb_remove_masked(id)
constexpr uint32_t kMount = 0x0C02047C;             // gdfs_init_mount_disc_and_load_root_directory()
constexpr uint32_t kChangeDirectory = 0x0C0209F6;   // gdfs_change_directory_by_path(path, table)
constexpr uint32_t kOpenDirEntry = 0x0C020C2C;      // gdfs_open_dir_entry_for_request(name, table)
constexpr uint32_t kCopyBytes = 0x0C030380;         // mem_copy_bytes(source, destination, count)
constexpr uint32_t kDeviceStatus = 0x0C020DE4;      // gdfs_device_get_status_word() -> drive status

constexpr uint32_t kContextCount = 0, kContextMethods = 12, kContextDirectory = 16, kContextRequest = 20,
                   kContextHandles = 24, kContextCurrent = 28, kContextWord32 = 32, kContextWord36 = 36,
                   kContextWord40 = 40, kContextVersion = 44, kContextReady = 52, kContextFlag56 = 56,
                   kContextReplaying = 58, kContextLoadState = 64;
constexpr uint32_t kFirstHandle = 4224, kHandleBytes = 84;
constexpr uint32_t kRequestOwner = 0, kRequestMarker = 4, kRequestSecond = 8, kRequestResult = 60, kRequestKind = 72,
                   kRequestInUse = 76, kRequestStatus = 80;
constexpr uint32_t kMethodReset = 0, kMethodRead = 40, kMethodReadPlain = 44, kMethodReplay = 48, kMethodRead52 = 52,
                   kMethodCommand56 = 56, kMethodCommand = 60, kMethodPoll = 64;
constexpr uint16_t kStatusStarted = 4;
constexpr int32_t kVersionWithReplay = 0x00010001;
constexpr int32_t kErrorFailed = -13, kErrorNoHandle = -9, kErrorRange = -32, kErrorTableFull = -12;
constexpr int32_t kLastProtectedSector = 45150;     // sectors below this (the disc's first session) are refused
constexpr uint32_t kSectorShift = 11;               // 2048-byte sectors
constexpr uint32_t kDirectoryEntries = 16, kEntryBytes = 44, kTableCapacity = 4, kTableWord8 = 8;
constexpr uint32_t kAllMasked = 15;
constexpr uint32_t kDriveReady = 6, kDriveIdle = 0;

uint32_t context() { return load<uint32_t>(kContextPointer); }
uint32_t method(uint32_t offset) { return load<uint32_t>(load<uint32_t>(context() + kContextMethods) + offset); }

// stc sr / shlr2 / shlr2 / and #15 / mov.l r0,@slot ; stc sr / and #-241 / or #0xf0 / ldc
void mask_interrupts(uint32_t slot) {
    store<uint32_t>(slot, interrupt_mask());
    set_interrupt_mask(kAllMasked);
}
uint32_t restore_interrupts(uint32_t slot) { return set_interrupt_mask(load<uint32_t>(slot)); }

// file_req_setup(context +20, 0, 0, 0): re-arms the internal request; 0 when it is busy.
uint32_t setup_internal_request() {
    return call_game<uint32_t>(kRequestSetup, load<uint32_t>(context() + kContextRequest), 0u, 0u, 0u);
}

// The request has been accepted by the device: result at +60, status 4 (and, for the readers, the kind at +72).
void record_started(uint32_t request, uint32_t result) {
    store<uint32_t>(request + kRequestResult, result);
    store<uint16_t>(request + kRequestStatus, kStatusStarted);
}

// Links the request as the one being served and calls the device's poll method (it reads no register).
void serve(uint32_t request) {
    store<uint32_t>(load<uint32_t>(request + kRequestOwner) + kContextCurrent, request);
    call_game(method(kMethodPoll));
}

// The two path-table readers (0C020EEC, 0C020FF8): device method `entry`(start, count, buffer) with all interrupts
// masked. On a drive whose version word is 0x00010001 or later the read is recorded for replay (mode `mode`,
// context +58 set, the request marked with 0C1AA930, kind 8), otherwise the request gets kind 6.
int32_t start_recorded_read(uint32_t levelSlot, uint32_t entry, uint32_t mode, uint32_t start, uint32_t count,
                            uint32_t buffer) {
    const uint32_t request = setup_internal_request();
    if (request == 0) return kErrorFailed;
    mask_interrupts(levelSlot);
    const uint32_t result = call_game<uint32_t>(method(entry), start, count, buffer);
    if (result != 0) {
        record_started(request, result);
        if (load<int32_t>(context() + kContextVersion) >= kVersionWithReplay) {
            store<uint16_t>(context() + kContextReplaying, 1);
            store<uint32_t>(kReplayMode, mode);
            store<uint32_t>(kReplayStart, start);
            store<uint32_t>(kReplayCount, count);
            store<uint32_t>(kReplayBuffer, buffer);
            store<uint32_t>(request + kRequestMarker, kReplayMarker);
            store<uint16_t>(request + kRequestKind, 8);
        } else {
            store<uint16_t>(request + kRequestKind, 6);
        }
        serve(request);
    }
    restore_interrupts(levelSlot);
    return result == 0 ? kErrorFailed : 0;
}

}  // namespace

// gdfs_reset_and_remount @0C0208AA (table entry 1): returns -1 without a context; otherwise closes every handle
// (the internal request and the handle-count others), resets the device (method +0) with all interrupts masked,
// clears the context's served request and flags, frees and re-links every handle to the context, re-points the
// internal request (+20) and the handle table (+24), initialises the internal request, restores the level and
// tail-calls the mount (gdfs_init_mount_disc_and_load_root_directory).
int32_t gdfs_reset_and_remount() {
    {
        GuestFrame frame(28);   // r10..r14, pr and the saved level
        uint32_t ctx = context();
        if (ctx == 0) return -1;
        uint32_t handle = ctx + kFirstHandle;
        for (int32_t index = 0; index < load<int32_t>(context() + kContextCount) + 1; ++index, handle += kHandleBytes) {
            loop_back_edge(0x0C0208D0);
            call_game(kClose, handle);
        }
        mask_interrupts(frame[0]);
        call_game(method(kMethodReset));
        store<uint16_t>(context() + kContextFlag56, 0);
        store<uint32_t>(context() + kContextWord32, 0);
        store<uint32_t>(context() + kContextCurrent, 0);
        store<uint16_t>(context() + kContextReplaying, 0);
        handle = context() + kFirstHandle;
        for (int32_t index = 0; index < load<int32_t>(context() + kContextCount) + 1; ++index, handle += kHandleBytes) {
            loop_back_edge(0x0C02091E);
            store<uint16_t>(handle + kRequestInUse, 0);
            store<uint32_t>(handle + kRequestOwner, context());
        }
        ctx = context();
        store<uint32_t>(ctx + kContextRequest, ctx + kFirstHandle);
        ctx = context();
        store<uint32_t>(ctx + kContextHandles, ctx + kFirstHandle + kHandleBytes);
        call_game(kRequestInit, load<uint32_t>(context() + kContextRequest), 0u, 0u, 0u);
        restore_interrupts(frame[0]);
    }
    return tail_call_game<int32_t>(kMount);
}

// gdfs_shutdown_close_all @0C020994 (table entry 2): removes the file system's two interrupt handlers (when
// installed) and forgets their ids, closes every handle (the internal request and the handle-count others) and
// clears the context pointer.
void gdfs_shutdown_close_all() {
    GuestFrame frame(24);   // r10..r14 and pr
    if (load<uint32_t>(kServerHandlerSlot) != 0) call_game(kRemoveCallback, load<uint32_t>(kServerHandlerSlot));
    if (load<uint32_t>(kTailHandlerSlot) != 0) call_game(kRemoveCallback, load<uint32_t>(kTailHandlerSlot));
    store<uint32_t>(kServerHandlerSlot, 0);
    store<uint32_t>(kTailHandlerSlot, 0);
    uint32_t handle = context() + kFirstHandle;
    // Each pass enters the loop body through the original's back-edge check (it branches to the test first).
    for (int32_t index = 0; index < load<int32_t>(context() + kContextCount) + 1; ++index, handle += kHandleBytes) {
        loop_back_edge(0x0C0209D4);
        call_game(kClose, handle);
    }
    store<uint32_t>(kContextPointer, 0);
}

// gdfs_change_directory_by_path_leaf_entry @0C020B08 (table entry 6): `bra` to gdfs_change_directory_by_path.
int32_t gdfs_change_directory_entry(uint32_t path, uint32_t table) {
    return tail_call_game<int32_t>(kChangeDirectory, path, table);
}

// gdfs_set_current_directory_from_table @0C020B0C (table entry 7): copies the directory table `table` (word +0 the
// entry count, +8 a word, 44-byte entries from +16) into the current directory table, at most as many entries as
// that one holds (its word +4); the current table's +8 and count are set. Returns 0, or -12 when entries did not
// fit.
int32_t gdfs_set_current_directory_from_table(uint32_t table) {
    GuestFrame frame(32);   // r8..r14 and pr
    const int32_t count = load<int32_t>(table);
    const uint32_t current = load<uint32_t>(context() + kContextDirectory);
    const int32_t capacity = load<int32_t>(current + kTableCapacity);
    const int32_t copied = capacity > count ? count : capacity;
    store<uint32_t>(current + kTableWord8, load<uint32_t>(table + kTableWord8));
    uint32_t source = table + kDirectoryEntries, destination = current + kDirectoryEntries;
    int32_t index = 0;
    if (copied > 0) {
        for (;;) {
            call_game(kCopyBytes, source, destination, static_cast<int32_t>(kEntryBytes));
            destination += kEntryBytes;
            source += kEntryBytes;
            ++index;
            if (index >= copied) break;
            loop_back_edge(0x0C020B42);
        }
    }
    store<int32_t>(current, index);
    return capacity >= count ? 0 : kErrorTableFull;
}

// gdfs_open_dir_entry_for_request_alternate_entry @0C020CA8 (table entry 11): `bra` to
// gdfs_open_dir_entry_for_request.
uint32_t gdfs_open_dir_entry_entry(uint32_t name, uint32_t table) {
    return tail_call_game<uint32_t>(kOpenDirEntry, name, table);
}

// gdfs_open_sector_range_request @0C020CAC (table entry 12): opens a file request on `sectors` sectors from
// `start` in the first free handle. Start sectors below 45150 are refused (error -32 recorded); no free handle
// records -9. Returns the handle (error word 0 recorded) or 0.
uint32_t gdfs_open_sector_range_request(int32_t start, uint32_t sectors) {
    GuestFrame frame(16);   // r12..r14 and pr
    if (start < kLastProtectedSector) {
        call_game(kSetErrorWord, static_cast<uint32_t>(kErrorRange));
        return 0;
    }
    const uint32_t bytes = sectors << kSectorShift;
    const uint32_t ctx = context();
    uint32_t handle = load<uint32_t>(ctx + kContextHandles);
    for (int32_t index = 0; index < load<int32_t>(ctx + kContextCount);) {
        loop_back_edge(0x0C020CD6);
        if (load<int16_t>(handle + kRequestInUse) == 0) {
            call_game(kRequestInit, handle, 0u, static_cast<uint32_t>(start), bytes);
            call_game(kSetErrorWord, 0u);
            return handle;
        }
        handle += kHandleBytes;
        ++index;
    }
    call_game(kSetErrorWord, static_cast<uint32_t>(kErrorNoHandle));
    return 0;
}

// file_ctx_get_word_48 @0C020D42, _28 @0C020D4A, _20 @0C020D52 (table entries 14, 9, 10): context words.
uint32_t gdfs_context_word_48() { return load<uint32_t>(context() + 48); }
uint32_t gdfs_served_request() { return load<uint32_t>(context() + kContextCurrent); }
uint32_t gdfs_internal_request() { return load<uint32_t>(context() + kContextRequest); }

// gdfs_start_request_device_slot_38_and_wait @0C020D5A (table entry 15): device method +56(a, b) on the internal
// request, then waits for it (gdFsWaitCompleteReq, whose result is returned); -13 when it could not start.
int32_t gdfs_device_command_56_and_wait(uint32_t a, uint32_t b) {
    GuestFrame frame(20);   // r14, pr, the two arguments and the saved level
    store<uint32_t>(frame[0], a);
    store<uint32_t>(frame[4], b);
    const uint32_t request = setup_internal_request();
    if (request == 0) return kErrorFailed;
    mask_interrupts(frame[8]);
    const uint32_t result =
        call_game<uint32_t>(method(kMethodCommand56), load<uint32_t>(frame[0]), load<uint32_t>(frame[4]));
    if (result != 0) {
        store<uint32_t>(request + kRequestResult, result);
        store<uint16_t>(request + kRequestStatus, kStatusStarted);
        store<uint32_t>(load<uint32_t>(request + kRequestOwner) + kContextCurrent, request);
    }
    restore_interrupts(frame[8]);
    if (result == 0) return kErrorFailed;
    return call_game<int32_t>(kWaitComplete, request);
}

// gdfs_start_request_device_slot_3c_command_14 @0C020E1C (table entry 17): device method +60(1, 14, context + 64)
// on the internal request (kind 10).
int32_t gdfs_start_command_14() {
    GuestFrame frame(20);   // r12..r14, pr and the saved level
    const uint32_t request = setup_internal_request();
    if (request == 0) return kErrorFailed;
    mask_interrupts(frame[0]);
    const uint32_t entry = method(kMethodCommand);
    const uint32_t result = call_game<uint32_t>(entry, 1u, 14u, context() + kContextLoadState);
    if (result != 0) {
        record_started(request, result);
        store<uint16_t>(request + kRequestKind, 10);
        serve(request);
    }
    restore_interrupts(frame[0]);
    return result == 0 ? kErrorFailed : 0;
}

// file_ctx_set_words_36_40_masked @0C020EAC (table entry 26): stores the two words at context +36 and +40 with
// all interrupts masked; returns the restored SR (left in r0).
uint32_t gdfs_set_context_words_36_40(uint32_t a, uint32_t b) {
    const uint32_t level = interrupt_mask();
    set_interrupt_mask(kAllMasked);
    store<uint32_t>(context() + kContextWord36, a);
    store<uint32_t>(context() + kContextWord40, b);
    return set_interrupt_mask(level);
}

// gdfs_start_read_request_checked_against_session_start @0C020EEC (table entry 18): reads `count` sectors from
// `start` into `buffer` (device method +40, replay mode 1). With a path table of kind 1 both start and count are
// moved by the record's s16 +2 minus 4. Starts below 3 are refused (-13).
int32_t gdfs_start_read_from_session(int32_t start, int32_t count, uint32_t buffer) {
    GuestFrame frame(32);   // r10..r14, pr, the buffer and the saved level
    store<uint32_t>(frame[0], buffer);
    const uint32_t record = load<uint32_t>(kPathTablePointer);
    if (load<int16_t>(record) == 1) {
        const int32_t shift = load<int16_t>(record + 2) - 4;
        count += shift;
        start += shift;
    }
    if (start < 3) return kErrorFailed;
    return start_recorded_read(frame[4], kMethodRead, 1, static_cast<uint32_t>(start), static_cast<uint32_t>(count),
                               load<uint32_t>(frame[0]));
}

// gdfs_start_read_request_checked_against_45150 @0C020FF8 (table entry 19): reads `count` sectors from `start`
// into `buffer` (device method +44, replay mode 2); starts below 45150 are refused (-13).
int32_t gdfs_start_read_from_second_session(int32_t start, uint32_t count, uint32_t buffer) {
    GuestFrame frame(32);   // r11..r14, pr, buffer, count and the saved level
    store<uint32_t>(frame[4], count);
    store<uint32_t>(frame[0], buffer);
    if (start < kLastProtectedSector) return kErrorFailed;
    return start_recorded_read(frame[8], kMethodReadPlain, 2, static_cast<uint32_t>(start), load<uint32_t>(frame[4]),
                               load<uint32_t>(frame[0]));
}

// gdfs_start_request_device_slot_30 @0C0210F0 and its copy @0C02119A (table entries 20, 21): device method +48
// (no arguments) on the internal request; kind 8 and the marker 0C1AA934 when a read is being replayed (context
// +58) on a drive with version 0x00010001 or later, kind 6 otherwise.
int32_t gdfs_start_device_method_48() {
    GuestFrame frame(20);   // r12..r14, pr and the saved level
    const uint32_t request = setup_internal_request();
    if (request == 0) return kErrorFailed;
    mask_interrupts(frame[0]);
    // The method takes no arguments; it gets the registers file_req_setup left, as in the original.
    const uint32_t result = call_game<uint32_t>(method(kMethodReplay));
    if (result != 0) {
        record_started(request, result);
        if (load<int16_t>(context() + kContextReplaying) != 0 &&
            load<int32_t>(context() + kContextVersion) >= kVersionWithReplay) {
            store<uint32_t>(request + kRequestMarker, kOtherMarker);
            store<uint16_t>(request + kRequestKind, 8);
        } else {
            store<uint16_t>(request + kRequestKind, 6);
        }
        serve(request);
    }
    restore_interrupts(frame[0]);
    return result == 0 ? kErrorFailed : 0;
}

// gdfs_start_request_device_slot_30_or_34_by_mode @0C021256 (table entry 22): with interrupts masked, a replay flag
// (context +58) whose request markers 0C1AA930 / 0C1AA934 differ is cleared. Then, while replaying on a drive with
// version 0x00010001 or later, the recorded read is started again (method +40 in mode 1, +44 otherwise; kind 8,
// marker 0C1AA930); otherwise method +52(argument) is started (kind 6).
int32_t gdfs_restart_recorded_read(uint32_t argument) {
    GuestFrame frame(28);   // r11..r14, pr, the argument and the saved level
    store<uint32_t>(frame[0], argument);
    const uint32_t request = setup_internal_request();
    if (request == 0) return kErrorFailed;
    mask_interrupts(frame[4]);
    {
        const uint32_t ctx = context();
        if (load<int16_t>(ctx + kContextReplaying) != 0 &&
            load<uint32_t>(kReplayMarker) != load<uint32_t>(kOtherMarker)) {
            store<uint16_t>(ctx + kContextReplaying, 0);
        }
    }
    const uint32_t ctx = context();
    uint32_t result;
    if (load<int16_t>(ctx + kContextReplaying) != 0 && load<int32_t>(ctx + kContextVersion) >= kVersionWithReplay) {
        const uint32_t count = load<uint32_t>(kReplayCount);
        const uint32_t buffer = load<uint32_t>(kReplayBuffer);
        const uint32_t mode = load<uint32_t>(kReplayMode);
        const uint32_t start = load<uint32_t>(kReplayStart);
        const uint32_t methods = load<uint32_t>(ctx + kContextMethods);
        const uint32_t entry = load<uint32_t>(methods + (mode == 1 ? kMethodRead : kMethodReadPlain));
        result = call_game<uint32_t>(entry, start, count, buffer);
        if (result != 0) {
            record_started(request, result);
            store<uint32_t>(request + kRequestMarker, kReplayMarker);
            store<uint16_t>(request + kRequestKind, 8);
            serve(request);
        }
    } else {
        const uint32_t entry = load<uint32_t>(load<uint32_t>(ctx + kContextMethods) + kMethodRead52);
        result = call_game<uint32_t>(entry, load<uint32_t>(frame[0]));
        if (result != 0) {
            record_started(request, result);
            store<uint16_t>(request + kRequestKind, 6);
            serve(request);
        }
    }
    restore_interrupts(frame[4]);
    return result == 0 ? kErrorFailed : 0;
}

// gdfs_start_request_device_slot_3c_command_100 @0C021376 (table entry 23): device method +60(0, 100, context
// + 64) on the internal request (kind 7, `argument` stored at its +8).
int32_t gdfs_start_command_100(uint32_t argument) {
    GuestFrame frame(24);   // r12..r14, pr, the argument and the saved level
    store<uint32_t>(frame[0], argument);
    const uint32_t request = setup_internal_request();
    if (request == 0) return kErrorFailed;
    mask_interrupts(frame[4]);
    const uint32_t entry = method(kMethodCommand);
    const uint32_t result = call_game<uint32_t>(entry, 0u, 100u, context() + kContextLoadState);
    if (result != 0) {
        record_started(request, result);
        store<uint16_t>(request + kRequestKind, 7);
        store<uint32_t>(request + kRequestSecond, load<uint32_t>(frame[0]));
        serve(request);
    }
    restore_interrupts(frame[4]);
    return result == 0 ? kErrorFailed : 0;
}

// gdfs_ensure_disc_ready_or_start_command_14 @0C02140C (table entry 27): 1 when the disc is known ready (context
// +52) or the drive reports status 6 (then noted); with drive status 0 it starts command 14 and returns 0; any
// other status returns 0.
int32_t gdfs_ensure_disc_ready() {
    GuestFrame frame(4);   // pr
    if (load<int32_t>(context() + kContextReady) == 1) return 1;
    const uint32_t status = call_game<uint32_t>(kDeviceStatus);
    if (status == kDriveReady) {
        store<uint32_t>(context() + kContextReady, 1);
        return 1;
    }
    if (status == kDriveIdle) call_game(0x0C020E1C);
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C0208AA, gdfs_reset_and_remount,
                  game::sdk::gdfs_reset_and_remount)
VS2_GAME_FUNCTION(0x0C020994, gdfs_shutdown_close_all, game::sdk::gdfs_shutdown_close_all)
VS2_GAME_FUNCTION(0x0C020B08, gdfs_change_directory_by_path_leaf_entry, game::sdk::gdfs_change_directory_entry)
VS2_GAME_FUNCTION(0x0C020B0C, gdfs_set_current_directory_from_table, game::sdk::gdfs_set_current_directory_from_table)
VS2_GAME_FUNCTION(0x0C020CA8, gdfs_open_dir_entry_for_request_alternate_entry, game::sdk::gdfs_open_dir_entry_entry)
VS2_GAME_FUNCTION(0x0C020CAC, gdfs_open_sector_range_request, game::sdk::gdfs_open_sector_range_request)
VS2_GAME_FUNCTION(0x0C020D42, file_ctx_get_word_48, game::sdk::gdfs_context_word_48)
VS2_GAME_FUNCTION(0x0C020D4A, gdfs_get_served_request, game::sdk::gdfs_served_request)
VS2_GAME_FUNCTION(0x0C020D52, gdfs_get_internal_request, game::sdk::gdfs_internal_request)
VS2_GAME_FUNCTION(0x0C020D5A, gdfs_device_command_56_and_wait, game::sdk::gdfs_device_command_56_and_wait)
VS2_GAME_FUNCTION(0x0C020E1C, gdfs_start_request_device_slot_3c_command_14, game::sdk::gdfs_start_command_14)
VS2_GAME_FUNCTION(0x0C020EAC, file_ctx_set_words_36_40_masked, game::sdk::gdfs_set_context_words_36_40)
VS2_GAME_FUNCTION(0x0C020EEC, gdfs_start_read_request_checked_against_session_start,
                  game::sdk::gdfs_start_read_from_session)
VS2_GAME_FUNCTION(0x0C020FF8, gdfs_start_read_request_checked_against_45150,
                  game::sdk::gdfs_start_read_from_second_session)
VS2_GAME_FUNCTION(0x0C0210F0, gdfs_start_request_device_slot_30, game::sdk::gdfs_start_device_method_48)
VS2_GAME_FUNCTION(0x0C02119A, gdfs_start_request_device_slot_30_duplicate, game::sdk::gdfs_start_device_method_48)
VS2_GAME_FUNCTION(0x0C021256, gdfs_restart_recorded_read, game::sdk::gdfs_restart_recorded_read)
VS2_GAME_FUNCTION(0x0C021376, gdfs_start_request_device_slot_3c_command_100, game::sdk::gdfs_start_command_100)
VS2_GAME_FUNCTION(0x0C02140C, gdfs_ensure_disc_ready_or_start_command_14, game::sdk::gdfs_ensure_disc_ready)
