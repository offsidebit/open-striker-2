// The flash-memory manager of the Katana SDK (libshinobi fmMng*): queueing a block read and stepping the request.
//
// The manager's state is a record reached through the pointer at 0C18AB58 (null before initialisation). A request
// is a code in +28 (0 none, 1 read, 2 the other request kind 0C03F804 serves); while it runs the status in +32 is 2,
// and it ends with 1 (done) or 3 (failed) and the step routine's result in +44. Every access goes through the
// pointer again, as the library does.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kManagerPointer = 0x0C18AB58;

class FlashManager : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t block_count() const { return load<int32_t>(at(20)); }
    uint32_t request() const { return load<uint32_t>(at(28)); }
    void set_request(uint32_t v) const { store<uint32_t>(at(28), v); }
    uint32_t status() const { return load<uint32_t>(at(32)); }
    void set_status(uint32_t v) const { store<uint32_t>(at(32), v); }
    void set_block(int32_t v) const { store<int32_t>(at(40), v); }
    void set_result(uint32_t v) const { store<uint32_t>(at(44), v); }
    void set_buffer(uint32_t v) const { store<uint32_t>(at(48), v); }
};

FlashManager manager() { return FlashManager(load<uint32_t>(kManagerPointer)); }

constexpr uint32_t kRequestNone = 0, kRequestRead = 1, kRequestOther = 2;
constexpr uint32_t kStatusIdle = 0, kStatusDone = 1, kStatusBusy = 2, kStatusFailed = 3;

}  // namespace

// fmMngRead: queues the read of flash block `block` into `buffer`; flash_manager_status_step carries it out.
// Returns 0, -11 before initialisation, -9 while another request is pending, -5 for a block out of range.
int32_t fm_mng_read(int32_t block, uint32_t buffer) {
    constexpr int32_t kErrorNotInitialised = -11, kErrorBusy = -9, kErrorBadBlock = -5;
    const FlashManager state = manager();
    if (!state) return kErrorNotInitialised;
    if (state.request() != kRequestNone) return kErrorBusy;
    if (block < 0 || block >= state.block_count()) return kErrorBadBlock;
    state.set_request(kRequestRead);
    manager().set_status(kStatusBusy);
    manager().set_block(block);
    manager().set_buffer(buffer);
    return 0;
}

// One step of the pending request. A read is finished at once by checking the CRC of the block read
// (io_block_check_crc16); the other kind runs 0C03F804, which returns 1 while it is not finished. A finished request
// is cleared, its status set to done (result 0) or failed, and the result kept in +44; an unknown request code is
// cleared with status 0. Returns the status (0 before initialisation).
uint32_t flash_manager_status_step() {
    constexpr uint32_t kCheckReadBlock = 0x0C03F7AC;   // io_block_check_crc16(manager) -> 0 when the CRC matches
    constexpr uint32_t kStepOtherRequest = 0x0C03F804; // (manager) -> 1 while running, else 0 / error code
    constexpr uint32_t kStillRunning = 1;
    constexpr uint32_t kFrameBytes = 12;               // r13, r14 and pr
    GuestFrame frame(kFrameBytes);
    const FlashManager state = manager();
    if (!state) return kStatusIdle;
    const uint32_t request = state.request();
    if (request != kRequestNone) {
        uint32_t result = 0;
        bool report = true;   // the request ended: record its outcome
        if (request == kRequestRead) {
            result = call_game<uint32_t>(kCheckReadBlock, state.address());
            manager().set_request(kRequestNone);
        } else if (request == kRequestOther) {
            result = call_game<uint32_t>(kStepOtherRequest, state.address());
            report = result != kStillRunning;
            if (report) manager().set_request(kRequestNone);
        } else {
            state.set_request(kRequestNone);
            manager().set_status(kStatusIdle);
            report = false;
        }
        if (report) {
            manager().set_status(result == 0 ? kStatusDone : kStatusFailed);
            manager().set_result(result);
        }
    }
    return manager().status();
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C03F9F4, fmMngRead, game::sdk::fm_mng_read)
VS2_GAME_FUNCTION(0x0C03FA70, flash_manager_status_step, game::sdk::flash_manager_status_step)
