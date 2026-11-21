// System bring-up and status helpers: cache-control register write, hardware
// initialisation sequence, drive status mapping and small BIOS-call wrappers.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// Cache control register and the bits the game sets.
constexpr uint32_t kCacheControlRegister = 0xFF00001C;
constexpr uint32_t kCacheEnableBit = 0x800;
constexpr uint32_t kCacheSecondBit = 0x8;

constexpr uint32_t kSetInterruptMask = 0x0C051F08;
constexpr uint32_t kGdBiosCall0 = 0x0C02FCF0;
constexpr uint32_t kGdSendCommand = 40;           // command code of the 0x28 request
constexpr uint32_t kPortDBits = 0x0C03ECFC;       // PDTRA bits 8-9
constexpr uint32_t kSystemStatusRead = 0x0C032454;  // BIOS status byte decoded to 0..3
constexpr uint32_t kUncachedMirror = 0xA0000000;

constexpr uint32_t kInterruptRegsInit = 0x0C0499F0;
constexpr uint32_t kConfigureTimer = 0x0C0520FC;
constexpr uint32_t kNoopHook = 0x0C052038;
constexpr uint32_t kCpuWriteCcr = 0x0C051814;
constexpr uint32_t kTimerInit = 0x0C052254;
constexpr uint32_t kTimerConfigWord = 0x0C12AF0C;  // first argument of the timer configuration
constexpr uint32_t kTimerConfigArgument = 0x0C18AB68;
constexpr uint32_t kCcrValueWord = 0x0C12AF08;

constexpr uint32_t kGetDateTime = 0x0C023806;
constexpr uint32_t kDateYear = 0;                  // date record: halfword year
constexpr uint32_t kDateMonth = 2;                 // byte
constexpr uint32_t kDateDay = 3;                   // byte
constexpr uint32_t kTaGuardedLoad = 0x0C023094;
constexpr uint32_t kTaSetupHeader = 0x0C023128;
constexpr uint32_t kTaBuffer = 0x0C349F48;

constexpr uint32_t kTaCheckIdle = 0x0C023004;
constexpr int32_t kTaBusy = -1;

constexpr uint32_t kStatusToError = 0x0C03248E;
constexpr uint32_t kDriveErrorCode = 0x0C1AA84C;
constexpr uint32_t kErrorNotReady = 9;
constexpr uint32_t kErrorOpenTray = 26;
constexpr uint32_t kDriveStatusReady = 1;
constexpr uint32_t kDriveStatusNotReady = 0;
constexpr uint32_t kDriveStatusDisc = 2;
constexpr uint32_t kDriveNoError = 0;

constexpr uint32_t kTimerStartCh0 = 0x0C026730;
constexpr uint32_t kFrameFlush = 0x0C025980;
constexpr uint32_t kTimerRecordReset = 0x0C0267D0;
constexpr uint32_t kCopyFiveWords = 0x0C026090;
constexpr uint32_t kTimerCounterA = 0x0C3622FC;
constexpr uint32_t kTimerCounterB = 0x0C362300;

constexpr uint32_t kHookInstaller = 0x0C0229FA;    // thunk: registers the handler passed in the first argument
constexpr uint32_t kSecondHookInstaller = 0x0C022A00;
constexpr uint32_t kFirstHandler = 0x0C122356;
constexpr uint32_t kSecondHandler = 0x0C1223CA;

}  // namespace

// Sets the interrupt mask from the argument, then writes the cache control
// register with the enable bit forced on and sets bit 3 in a second write.
void cpu_write_ccr(uint32_t value) {
    GuestFrame frame(8);
    store<uint32_t>(frame[0], value);
    call_game<uint32_t>(kSetInterruptMask, value);
    const uint32_t first = (load<uint32_t>(frame[0]) & ~kCacheEnableBit) | kCacheEnableBit;
    store<uint32_t>(kCacheControlRegister, first);
    const uint32_t second = (load<uint32_t>(kCacheControlRegister) & ~kCacheSecondBit) | kCacheSecondBit;
    store<uint32_t>(kCacheControlRegister, second);
}

// Hardware bring-up: interrupt registers, timer configuration, cache control
// (through its uncached mirror), then the timer initialisation as a tail call.
void hardware_init() {
    {
        GuestFrame frame(4);
        call_game<void>(kInterruptRegsInit);
        call_game<void>(kConfigureTimer, load<uint32_t>(kTimerConfigWord), load<uint32_t>(kTimerConfigArgument));
        call_game<void>(kNoopHook);
        call_game<void>(kCpuWriteCcr | kUncachedMirror, load<uint32_t>(kCcrValueWord));
    }
    tail_call_game<void>(kTimerInit);
}

// 1 unless the TA reports the busy state (-1).
uint32_t ta_is_not_busy() {
    GuestFrame frame(8);
    const int32_t state = static_cast<int32_t>(call_game<uint32_t>(kTaCheckIdle));
    return state == kTaBusy ? 0u : 1u;
}

// Drive status (0..3 as decoded by the status reader) mapped to the game's
// drive error code, which is also stored: ready -> 0; not ready and unknown
// states -> 9; state 2 -> 9 when the argument is 1, otherwise 26.
uint32_t map_drive_status_to_error(uint32_t mode) {
    GuestFrame frame(16);
    store<uint32_t>(frame[0], mode);
    uint32_t error = kErrorNotReady;
    const uint32_t status = call_game<uint32_t>(kStatusToError);
    if (status == kDriveStatusReady) {
        error = kDriveNoError;
    } else if (status == kDriveStatusNotReady) {
        error = kErrorNotReady;
    } else if (status == kDriveStatusDisc) {
        error = load<uint32_t>(frame[0]) == 1 ? kErrorNotReady : kErrorOpenTray;
    }
    store<uint32_t>(kDriveErrorCode, error);
    return error;
}

// Combines the port D state with the BIOS status: 1 when port D bits 8-9 are
// zero, otherwise 2 for BIOS status 1 or 3 and 0 for the other statuses.
uint32_t combined_drive_status() {
    GuestFrame frame(8);
    const uint32_t port_bits = call_game<uint32_t>(kPortDBits);
    store<uint32_t>(frame[0], port_bits);
    const uint32_t status = call_game<uint32_t>(kSystemStatusRead);
    if (load<uint32_t>(frame[0]) == 0) return 1;
    switch (status) {
        case 1:
        case 3:
            return 2;
        default:
            return 0;
    }
}

// Sends GD command 0x28 with one argument word (second word zero) through the
// command wrapper; returns the wrapper's result.
uint32_t gd_send_command_28(uint32_t argument) {
    GuestFrame frame(16);
    store<uint32_t>(frame[0], argument);
    store<uint32_t>(frame[4], 0);
    return call_game<uint32_t>(kGdBiosCall0, kGdSendCommand, frame[0]);
}

// Resets the timers: starts channel 0, flushes the frame, resets the timer
// record and refreshes the five-word copy, then zeroes both counters.
void reset_timers() {
    {
        GuestFrame frame(4);
        call_game<void>(kTimerStartCh0);
        call_game<void>(kFrameFlush);
        call_game<void>(kTimerRecordReset);
        call_game<void>(kCopyFiveWords);
    }
    store<uint32_t>(kTimerCounterA, 0);
    store<uint32_t>(kTimerCounterB, 0);
}

// Installs the two timer/interrupt handlers: the first through its
// installer thunk, the second as a tail call.
void install_timer_hooks() {
    {
        GuestFrame frame(4);
        call_game<void>(kHookInstaller, kFirstHandler);
    }
    tail_call_game<void>(kSecondHookInstaller, kSecondHandler);
}

// Reads the clock into a local date record and returns the year (16 bits)
// and the two bytes at +2 and +3 (month and day) through three pointers.
void get_clock_year_month_day(uint32_t year_out, uint32_t month_out, uint32_t day_out) {
    GuestFrame frame(28);
    const uint32_t date = frame[12];
    call_game<uint32_t>(kGetDateTime, date);
    store<uint32_t>(year_out, load<uint16_t>(date + kDateYear));
    store<uint32_t>(month_out, load<uint8_t>(date + kDateMonth));
    store<uint32_t>(day_out, load<uint8_t>(date + kDateDay));
}

// Two chained TA-guarded calls: the first one's result becomes the fourth
// argument of the second (which also gets the fixed buffer address).
uint32_t ta_guarded_pair(uint32_t first, uint32_t second) {
    GuestFrame frame(16);
    const uint32_t result = call_game<uint32_t>(kTaGuardedLoad, first, second);
    store<uint32_t>(frame[8], result);
    return call_game<uint32_t>(kTaSetupHeader, first, second, kTaBuffer, result);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C051814, cpu_write_ccr, game::engine::cpu_write_ccr)
VS2_GAME_FUNCTION(0x0C04993C, sys_hardware_init, game::engine::hardware_init)
VS2_GAME_FUNCTION(0x0C1222A4, file_is_open, game::engine::ta_is_not_busy)
VS2_GAME_FUNCTION(0x0C12249C, gd_map_error_code, game::engine::map_drive_status_to_error)
VS2_GAME_FUNCTION(0x0C03248E, sys_check_status_b, game::engine::combined_drive_status)
VS2_GAME_FUNCTION(0x0C03032E, gd_send_cmd_0x28, game::engine::gd_send_command_28)
VS2_GAME_FUNCTION(0x0C10A13A, engine_get_clock_year_month_day, game::engine::get_clock_year_month_day)
VS2_GAME_FUNCTION(0x0C1220E0, engine_ta_guarded_pair, game::engine::ta_guarded_pair)
VS2_GAME_FUNCTION(0x0C122430, task_reset_timers, game::engine::reset_timers)
VS2_GAME_FUNCTION(0x0C122344, timer_install_hooks, game::engine::install_timer_hooks)
