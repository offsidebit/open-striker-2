// The GD file system's start-up: installs the server's interrupt handlers, asks the drive for its state, reads the
// disc's identity (the version digits and the boot header's title) and the root directory.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kContextPointer = 0x0C18A4F8;       // word: the file system context
constexpr uint32_t kServerHandlerSlot = 0x0C18A4FC;    // word: what irq_enable_source returned for the server step
constexpr uint32_t kTailHandlerSlot = 0x0C18A500;      // word: the same for the second handler
constexpr uint32_t kDriveInfo = 0x0C1AA8D8;            // 16 bytes the drive's method +76 fills in with its version text
constexpr uint32_t kPathTablePointer = 0x0C1AA910;     // word: the path table's current record
constexpr uint32_t kPathTableRecord = 0x0C1AA8F8;      // the record: s16 kind, s16 at +2, word +4, the title at +8
constexpr uint32_t kBootHeader = 0x8C0080F0;           // the disc's boot header in the system area
constexpr uint32_t kReadBuffer = 0x0C129A40;           // word: address of the sector read buffer

constexpr uint32_t kEnableSource = 0x0C0222D0;         // irq_enable_source(source, handler, priority, argument) -> id
constexpr uint32_t kServerStep = 0x0C020444;           // gdfs_server_step
constexpr uint32_t kTailHandler = 0x0C02042A;          // gdfs_tail_call_with_request_buffer_and_size
constexpr uint32_t kRequestSetup = 0x0C0214DE;         // file_req_setup(buffer, 0, 0, 0) -> request, 0 when none free
constexpr uint32_t kWaitComplete = 0x0C02144C;         // gdFsWaitCompleteReq(request) -> 0 or an error
constexpr uint32_t kReadSectors = 0x0C0203EC;          // file_read_sectors(buffer, sectors, state) -> 0 or an error
constexpr uint32_t kCheckSignature = 0x0C02013A;       // gd_check_cd001_sig(state) -> 1 when the volume is ISO 9660
constexpr uint32_t kGetLittleEndian = 0x0C020114;      // gdFsGetLE4(bytes)
constexpr uint32_t kFindRootEntry = 0x0C020B74;        // gdfs_find_dir_entry_in_root(record + 8, sector out) -> 0 when found
constexpr uint32_t kLoadDirectory = 0x0C030522;        // file_load_directory(state, sector, table, size)
constexpr uint32_t kCopyWord = 0x0C020452;             // gdfs_copy_word_16_to_60_when_first_word_ge_2(table)

constexpr uint32_t kContextCurrent = 28, kContextBuffer = 20, kContextDevice = 12, kContextTable = 16,
                   kContextVersion = 44, kContextReady = 56, kContextLoadState = 64, kContextRootSector = 4,
                   kContextRootSize = 8;
constexpr uint32_t kRequestContext = 0, kRequestHandle = 60, kRequestStatus = 80;
constexpr uint32_t kMethodGetHandle = 28, kMethodQuery = 32, kMethodVersion = 76;
constexpr uint32_t kSourceServer = 2304, kSourceTail = 2624, kPriorityServer = 80, kPriorityTail = 16;
constexpr uint32_t kHandleActive = 4;
constexpr uint32_t kSectorOffset = 150;
constexpr uint32_t kRootSectorField = 140, kRootSizeField = 132, kDirectorySectorField = 158, kDirectorySizeField = 166;
constexpr uint32_t kDriveStateNoDisc = 6, kDriveStateReady = 128;
constexpr int32_t kErrorSetup = -2, kErrorRead = -4, kErrorFormat = -5, kErrorTableFull = -12, kErrorNoDisc = -23,
                  kErrorMedium = -29;
constexpr uint32_t kTitleBytes = 12, kTitleOffset = 8, kBlankTitleByte = 32;

}  // namespace

// gdfs_init_mount_disc_and_load_root_directory @0C02047C: with the interrupt level raised to 15 (restored on every
// exit) it installs the two interrupt handlers once, claims two requests, asks the drive for its state and
// version, reads the disc's volume descriptor, checks the ISO 9660 signature, takes the root directory's sector
// and size from it, notes the title of the boot header in the path table's record and loads the root directory
// (and, for a path table of kind 1, the directory it names). Returns 0, -2 when the drive cannot be set up, -4 on
// a read error, -5 when the disc is not a valid volume or has no directory, -12 when the directory table is too
// small, -23 when there is no disc, or the drive's own error.
int32_t gdfs_init_mount_disc_and_load_root_directory() {
    GuestFrame frame(64);   // r8..r14, pr and 32 bytes of locals
    const LentRegister contextAddress(14, kContextPointer);
    store<uint32_t>(frame[12], interrupt_mask());
    store<uint32_t>(frame[0], kDriveInfo + 14);
    store<uint32_t>(frame[4], kDriveInfo + 15);
    store<uint32_t>(frame[8], frame[28]);
    store<uint32_t>(frame[16], kDriveInfo + 12);
    set_interrupt_mask(15);
    const auto context = [] { return load<uint32_t>(kContextPointer); };
    const auto done = [&](int32_t code) {
        set_interrupt_mask(load<uint32_t>(frame[12]) & 15);
        return code;
    };
    const auto device_method = [&](uint32_t offset) { return load<uint32_t>(load<uint32_t>(context() + kContextDevice) + offset); };

    if (load<uint32_t>(kServerHandlerSlot) == 0) {
        store<uint32_t>(kServerHandlerSlot,
                        call_game<uint32_t>(kEnableSource, kSourceServer, kServerStep, kPriorityServer, context()));
    }
    if (load<uint32_t>(kTailHandlerSlot) == 0) {
        store<uint32_t>(kTailHandlerSlot, call_game<uint32_t>(kEnableSource, kSourceTail, kTailHandler, kPriorityTail, context()));
    }

    // The first request: the drive's status.
    const uint32_t first = call_game<uint32_t>(kRequestSetup, load<uint32_t>(context() + kContextBuffer), 0u, 0u, 0u);
    if (first == 0) return done(kErrorSetup);
    const uint32_t handle = call_game_returning_to<uint32_t>(0x0C02050E, device_method(kMethodGetHandle));
    if (handle == 0) return done(kErrorSetup);
    store<uint32_t>(first + kRequestHandle, handle);
    store<uint16_t>(first + kRequestStatus, kHandleActive);
    store<uint32_t>(load<uint32_t>(first + kRequestContext) + kContextCurrent, first);
    const int32_t waited = call_game<int32_t>(kWaitComplete, first);
    if (call_game_returning_to<uint32_t>(0x0C020532, device_method(kMethodQuery), frame[24]) == 0) return done(kErrorSetup);
    if (waited != 0) {
        if (waited == kErrorMedium && load<uint32_t>(frame[24]) == kDriveStateNoDisc) return done(kErrorNoDisc);
        return done(waited);
    }
    if (load<uint32_t>(frame[28]) != kDriveStateReady) return done(kErrorFormat);

    // The second request: the drive's version text.
    const uint32_t second = call_game<uint32_t>(kRequestSetup, load<uint32_t>(context() + kContextBuffer), 0u, 0u, 0u);
    if (second == 0) return done(kErrorSetup);
    store<uint32_t>(context() + kContextVersion, 0);
    const uint32_t versionHandle = call_game_returning_to<uint32_t>(0x0C0205B6, device_method(kMethodVersion), kDriveInfo);
    if (versionHandle != 0) {
        store<uint32_t>(second + kRequestHandle, versionHandle);
        store<uint16_t>(second + kRequestStatus, kHandleActive);
        store<uint32_t>(load<uint32_t>(second + kRequestContext) + kContextCurrent, second);
        if (call_game<uint32_t>(kWaitComplete, second) == 0) {
            // "12.3"-style digits: the version number as three bytes of the context's word +44.
            const auto digit = [](uint32_t address) { return static_cast<uint32_t>(load<int8_t>(address)) - '0'; };
            store<uint32_t>(context() + kContextVersion, load<uint32_t>(context() + kContextVersion) | (digit(load<uint32_t>(frame[16])) << 16));
            store<uint32_t>(context() + kContextVersion, load<uint32_t>(context() + kContextVersion) | (digit(load<uint32_t>(frame[0])) << 8));
            store<uint32_t>(context() + kContextVersion, load<uint32_t>(context() + kContextVersion) | digit(load<uint32_t>(frame[4])));
        }
    }

    // The volume descriptor.
    if (call_game<uint32_t>(kReadSectors, load<uint32_t>(kReadBuffer), 1u, context() + kContextLoadState) != 0)
        return done(kErrorRead);
    if (call_game<uint32_t>(kCheckSignature, context() + kContextLoadState) == 0) return done(kErrorFormat);
    {
        const PushedWords address{context() + kContextRootSector};
        const uint32_t sector = call_game<uint32_t>(kGetLittleEndian, context() + kContextLoadState + kRootSectorField);
        store<uint32_t>(context() + kContextRootSector, sector);
    }
    store<uint32_t>(context() + kContextRootSector, load<uint32_t>(context() + kContextRootSector) + kSectorOffset);
    {
        const PushedWords address{context() + kContextRootSize};
        store<uint32_t>(context() + kContextRootSize,
                        call_game<uint32_t>(kGetLittleEndian, context() + kContextLoadState + kRootSizeField));
    }

    // The boot header's title, as the path table's first record.
    store<uint32_t>(kPathTablePointer, kPathTableRecord);
    store<uint16_t>(kPathTableRecord, static_cast<uint16_t>(load<int8_t>(kBootHeader + 12)));
    if (load<int16_t>(load<uint32_t>(kPathTablePointer)) == 1) {
        store<uint16_t>(load<uint32_t>(kPathTablePointer) + 2, static_cast<uint16_t>(load<int8_t>(kBootHeader + 13)));
        store<uint32_t>(load<uint32_t>(kPathTablePointer) + 4, 0);
        uint32_t destination = load<uint32_t>(kPathTablePointer) + kTitleOffset;
        uint32_t source = kBootHeader;
        for (uint32_t count = 0;;) {
            if (load<int8_t>(source) == kBlankTitleByte) break;
            const uint8_t character = load<uint8_t>(source++);
            ++count;
            store<uint8_t>(destination, character);
            const bool full = count >= kTitleBytes;
            ++destination;
            if (full) break;
            loop_back_edge(0x0C020682);
        }
        store<uint8_t>(destination, 0);
    }

    // The root directory.
    const uint32_t directorySector =
        call_game<uint32_t>(kGetLittleEndian, context() + kContextLoadState + kDirectorySectorField) + kSectorOffset;
    const uint32_t directorySize = call_game<uint32_t>(kGetLittleEndian, context() + kContextLoadState + kDirectorySizeField);
    store<uint32_t>(load<uint32_t>(context() + kContextTable) + 8, 0);
    int32_t result = call_game<int32_t>(kLoadDirectory, context() + kContextLoadState, directorySector,
                                        load<uint32_t>(context() + kContextTable), directorySize);
    if (result == kErrorTableFull) return done(result);
    if (result != 0) return done(kErrorRead);
    if (load<uint32_t>(load<uint32_t>(context() + kContextTable)) == 0) return done(kErrorFormat);

    // A path table of kind 1 also names a directory to load.
    const uint32_t record = load<uint32_t>(kPathTablePointer);
    if (load<int16_t>(record) == 1) {
        if (call_game<uint32_t>(kFindRootEntry, record + 8, frame[20]) != 0) return done(kErrorRead);
        const uint32_t sector = load<uint32_t>(frame[20]);
        store<uint32_t>(load<uint32_t>(kPathTablePointer) + 4, sector);
        result = call_game<int32_t>(kLoadDirectory, context() + kContextLoadState, sector, load<uint32_t>(context() + kContextTable), 1u);
        if (result == kErrorTableFull) return done(result);
        if (result != 0) return done(kErrorRead);
        if (load<uint32_t>(load<uint32_t>(context() + kContextTable)) == 0) return done(kErrorFormat);
        call_game(kCopyWord, load<uint32_t>(context() + kContextTable));
    }
    store<uint16_t>(context() + kContextReady, 1);
    return done(0);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C02047C, gdfs_init_mount_disc_and_load_root_directory,
                  game::sdk::gdfs_init_mount_disc_and_load_root_directory)
