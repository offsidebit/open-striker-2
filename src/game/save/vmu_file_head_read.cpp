// Reading the head of a memory card file: the read is started by name, the slot is waited for, the file block is
// built at the fixed descriptor and 128 bytes of its payload are copied out (read_file_payload in vmu_files.cpp
// is the same tail with the payload's own size).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kBeginRead = 0x0C02323C;       // vmu_begin_operation_14_with_name(slot, name, descriptor, 0; mode)
constexpr uint32_t kCheckIdle = 0x0C023004;       // ta_check_idle(slot) -> -1 while the slot is busy
constexpr uint32_t kBuildBlock = 0x0C02360C;      // vmu_build_block_crc(output block, descriptor) -> status
constexpr uint32_t kCopyWords = 0x0C10CDD0;       // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kFileDescriptor = 0x0C349F48;
constexpr uint32_t kBuildStatus = 0x0C349F1B;     // byte: status of the last block build
constexpr uint32_t kReadMode = 2;                 // the word pushed for the begin call
constexpr uint32_t kHeadBytes = 128;
constexpr uint32_t kBlockPayloadOffset = 88;      // word of the built block: address of the payload
constexpr int32_t kBusy = -1;
constexpr uint32_t kIdleLoop = 0x0C122168;

// The frame: saved r11..r13 and pr (16 bytes) above 104 bytes of locals - the destination at +0, the name at +4
// and the 96-byte block from +8.
constexpr uint32_t kFrameBytes = 120;
constexpr uint32_t kDestinationLocal = 0, kNameLocal = 4, kBlockLocal = 8;

}  // namespace

// engine_vmu_block_crc_check @0C12213E: (slot, destination, name). Starts the read of file `name` on card slot
// `slot`; when that fails, returns its (nonzero) result. Otherwise waits until the slot is idle, builds the file
// block (its status byte goes to 0C349F1B), copies 128 bytes from the block's payload to `destination` and
// returns 0.
int32_t read_file_head(uint32_t slot, uint32_t destination, uint32_t name) {
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kDestinationLocal], destination);
    store<uint32_t>(frame[kNameLocal], name);
    int32_t result;
    {
        const PushedWords mode{kReadMode};
        result = call_game<int32_t>(kBeginRead, slot, load<uint32_t>(frame[kNameLocal]), kFileDescriptor, 0u);
    }
    if (result != 0) return result;
    while (call_game<int32_t>(kCheckIdle, slot) == kBusy) loop_back_edge(kIdleLoop);
    const uint32_t block = frame[kBlockLocal];
    const uint32_t status = call_game<uint32_t>(kBuildBlock, block, kFileDescriptor);
    store<uint8_t>(kBuildStatus, static_cast<uint8_t>(status));
    call_game(kCopyWords, load<uint32_t>(frame[kDestinationLocal]), load<uint32_t>(block + kBlockPayloadOffset),
              kHeadBytes);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C12213E, engine_vmu_block_crc_check, game::save::read_file_head)
