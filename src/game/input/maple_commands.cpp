// Maple command front ends of the driver: the senders that format the argument block of GET_MEDIA_INFO (10),
// BLOCK_READ (11), BLOCK_WRITE (12) and GET_LAST_ERROR (13), the busy-lock wrapper around each sender, and the
// wrappers that run a pending service poll after the locked command.
//
// The block commands address the storage with the function word and a location word packing the partition (top
// byte), the phase (next byte) and the block number (low halfword).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/functions.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kBusyByteHolder = 0x0C052610;  // word: address of the byte used as a busy lock
constexpr uint32_t kBusyMessage = 0x0C12A844;     // message handed to the fatal-error reporter

constexpr uint32_t kCommandGetMediaInfo = 10;
constexpr uint32_t kMediaInfoWordCount = 2;
constexpr uint32_t kCommandBlockRead = 11, kCommandBlockWrite = 12, kCommandGetLastError = 13;
constexpr uint32_t kBlockArgumentWords = 2;   // the function word and the location word
constexpr uint32_t kLockedBit = 0x80;
constexpr int32_t kErrorBusy = -2;

// test-and-set on the lock byte: sets bit 7 and reports whether it was clear.
bool take_busy_lock() {
    const uint32_t address = load<uint32_t>(kBusyByteHolder);
    const uint8_t previous = load<uint8_t>(address);
    store<uint8_t>(address, static_cast<uint8_t>(previous | kLockedBit));
    return previous == 0;
}

// The location word of the block commands.
uint32_t block_location(uint32_t partition, uint32_t phase, uint32_t block) {
    return partition << 24 | phase << 16 | block;
}

// Sends a block command whose two-word argument block (function, location) sits in the sender's frame; `data` and
// `dataWords` are the data's address and word count.
uint32_t send_block_command(uint32_t port, uint32_t code, uint32_t function, uint32_t location, uint32_t data,
                            uint32_t dataWords) {
    GuestFrame frame(16);
    store<uint32_t>(frame[0], function);
    store<uint32_t>(frame[4], location);
    return call::maple_send_command(port, code, frame[0], kBlockArgumentWords, data, dataWords);
}

// Reports the busy lock as taken; the caller then returns -2.
void report_busy() { call::maple_device_entry_or_null(PrintfWords{kBusyMessage}); }

// Releases the lock taken by take_busy_lock.
void release_busy_lock() { store<uint8_t>(load<uint32_t>(kBusyByteHolder), 0); }

// Runs the service poll when one is pending; `result` is the command's result, kept in the caller's frame word.
uint32_t poll_if_pending(uint32_t frameWord, uint32_t result) {
    store<uint32_t>(frameWord, result);
    if (MapleContext::current().poll_pending() != 0) {
        static_cast<uint32_t>(call::maple_service_poll());
    }
    return load<uint32_t>(frameWord);
}

}  // namespace

// GET_MEDIA_INFO sender: builds a two-word argument block (the sub-port
// word, then the flag byte moved to the top byte) and sends command 10.
uint32_t send_get_media_info(uint32_t port, uint32_t sub_port, uint32_t flags) {
    GuestFrame frame(16);
    store<uint32_t>(frame[0], sub_port);
    store<uint32_t>(frame[4], flags << 24);
    return call::maple_send_command(port, kCommandGetMediaInfo, frame[0], kMediaInfoWordCount, 0u, 0u);
}

// Takes the busy lock around the media-info sender; -2 (after reporting) when
// the lock was already taken. The lock is released afterwards.
int32_t get_media_info_locked(uint32_t port, uint32_t sub_port, uint32_t flags) {
    if (!take_busy_lock()) {
        report_busy();
        return kErrorBusy;
    }
    const uint32_t result = call::maple_cmd_send_cmd10(port, sub_port, flags);
    store<uint8_t>(load<uint32_t>(kBusyByteHolder), 0);
    return static_cast<int32_t>(result);
}

// Locked media-info request followed by a service poll when one is pending;
// returns the request's result.
uint32_t get_media_info_and_poll(uint32_t port, uint32_t sub_port, uint32_t flags) {
    GuestFrame frame(8);
    const uint32_t result = static_cast<uint32_t>(call::mpdrv_set_getminfo(port, sub_port, flags));
    store<uint32_t>(frame[0], result);
    if (MapleContext::current().poll_pending() != 0) {
        static_cast<uint32_t>(call::maple_service_poll());
    }
    return load<uint32_t>(frame[0]);
}

// BLOCK_READ sender: block `block` of `partition` / `phase` of `function`'s storage.
uint32_t send_block_read(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    return send_block_command(port, kCommandBlockRead, function, block_location(partition, phase, block), 0, 0);
}

// BLOCK_WRITE sender: as BLOCK_READ, with the data pointer and its word count.
uint32_t send_block_write(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                          uint32_t data, uint32_t dataWords) {
    return send_block_command(port, kCommandBlockWrite, function, block_location(partition, phase, block), data,
                              dataWords);
}

// GET_LAST_ERROR sender, with the same location word as the block commands.
uint32_t send_get_last_error(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    return send_block_command(port, kCommandGetLastError, function, block_location(partition, phase, block), 0, 0);
}

// The busy-lock wrappers of the three senders: -2 (after reporting) when the lock was already taken, else the
// sender's result.
int32_t block_read_locked(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    if (!take_busy_lock()) {
        report_busy();
        return kErrorBusy;
    }
    const uint32_t result = call::maple_cmd_send_cmd11(port, function, partition, phase, block);
    release_busy_lock();
    return static_cast<int32_t>(result);
}

int32_t block_write_locked(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                           uint32_t data, uint32_t dataWords) {
    if (!take_busy_lock()) {
        report_busy();
        return kErrorBusy;
    }
    const uint32_t result = call::maple_cmd_send_cmd12(port, function, partition, phase, block, data, dataWords);
    release_busy_lock();
    return static_cast<int32_t>(result);
}

int32_t get_last_error_locked(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    if (!take_busy_lock()) {
        report_busy();
        return kErrorBusy;
    }
    const uint32_t result = call::maple_cmd_send_cmd13(port, function, partition, phase, block);
    release_busy_lock();
    return static_cast<int32_t>(result);
}

// The locked block commands followed by a service poll when one is pending; each returns the command's result.
uint32_t block_read_and_poll(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    GuestFrame frame(8);
    const uint32_t result = static_cast<uint32_t>(call::maple_block_read_locked(port, function, partition, phase,
                                                                                block));
    return poll_if_pending(frame[0], result);
}

uint32_t block_write_and_poll(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block,
                              uint32_t data, uint32_t dataWords) {
    GuestFrame frame(8);
    const uint32_t result = static_cast<uint32_t>(call::maple_block_write_locked(port, function, partition, phase,
                                                                                 block, data, dataWords));
    return poll_if_pending(frame[0], result);
}

uint32_t get_last_error_and_poll(uint32_t port, uint32_t function, uint32_t partition, uint32_t phase, uint32_t block) {
    GuestFrame frame(8);
    const uint32_t result = static_cast<uint32_t>(call::maple_get_last_error_locked(port, function, partition, phase,
                                                                                    block));
    return poll_if_pending(frame[0], result);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03E9C8, maple_cmd_send_cmd10, game::input::send_get_media_info)
VS2_GAME_FUNCTION(0x0C03E99C, mpdrv_set_getminfo, game::input::get_media_info_locked)
VS2_GAME_FUNCTION(0x0C03121A, maple_cmd_getminfo_poll, game::input::get_media_info_and_poll)
VS2_GAME_FUNCTION(0x0C03EA20, maple_cmd_send_cmd11, game::input::send_block_read)
VS2_GAME_FUNCTION(0x0C03EA88, maple_cmd_send_cmd12, game::input::send_block_write)
VS2_GAME_FUNCTION(0x0C03EAEA, maple_cmd_send_cmd13, game::input::send_get_last_error)
VS2_GAME_FUNCTION(0x0C03E9EE, maple_block_read_locked, game::input::block_read_locked)
VS2_GAME_FUNCTION(0x0C03EA4E, maple_block_write_locked, game::input::block_write_locked)
VS2_GAME_FUNCTION(0x0C03EAB8, maple_get_last_error_locked, game::input::get_last_error_locked)
VS2_GAME_FUNCTION(0x0C031260, maple_block_read_and_poll, game::input::block_read_and_poll)
VS2_GAME_FUNCTION(0x0C03128C, maple_block_write_and_poll, game::input::block_write_and_poll)
VS2_GAME_FUNCTION(0x0C0312C0, maple_get_last_error_and_poll, game::input::get_last_error_and_poll)
