// Calls into the BIOS and the disc/device layer, plus small engine routines
// that wrap other game functions.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// BIOS entry points are reached through words of the BIOS vector area.
constexpr uint32_t kGdromVector = 0x8C0000BC;   // GD-ROM syscall; r7 selects the call
constexpr uint32_t kSystemVector = 0x8C0000B0;  // r7 = 3
constexpr uint32_t kFlashVector = 0x8C0000B8;   // flash ROM; r7 = 0 info, 1 read, 2 write

constexpr uint32_t kDeviceContextPointer = 0x0C18A508;  // word: address of the disc device object
constexpr uint32_t kDeviceSlot3C = 60;                  // device object: function words
constexpr uint32_t kDeviceSlot54 = 84;

constexpr uint32_t kGdCheckDrive = 0x0C02FD40;
constexpr uint32_t kGdErrorCode = 0x0C1AA84C;           // word read by gd_get_error_code
constexpr uint32_t kErrorStatusWord = 0x0C362304;
constexpr uint32_t kErrorStatusCode = 0x0C362308;
constexpr int32_t kErrorStatusRetry = -4;
constexpr uint32_t kErrorCodeA = 9;
constexpr uint32_t kErrorCodeB = 26;

constexpr uint32_t kDriveErrorFlag = 0x0C1A0230;        // word: set once the fatal path has been requested
constexpr uint32_t kDeviceCall54 = 0x0C021EE8;
constexpr uint32_t kDeviceStateByte = 0x0C345FA7;
constexpr uint32_t kFatalError = 0x0C10D9EC;            // fatal_error(a, b)
constexpr uint32_t kDeviceStateOk = 4;
constexpr uint32_t kDeviceCall54Trigger = 6;

constexpr uint32_t kTimerRead = 0x0C026A00;
constexpr uint32_t kTimerSample = 0x0C1AC200;
constexpr uint32_t kTimerResetTarget = 0x0C04B44C;
constexpr uint32_t kTimerResetArgument = 0x0C1AC130;
constexpr uint32_t kFrameFlush = 0x0C025980;            // gfx_flush_frame
constexpr uint32_t kFrameFinish = 0x0C03213E;
constexpr uint32_t kTaGuarded = 0x0C022FA4;
constexpr uint32_t kMemCompareHelper = 0x0C03CD00;

constexpr uint32_t kParseBlock = 0x0C03B200;            // asset block parser: (a, b, cursor, &cursor, 0)
constexpr uint32_t kMiscWord = 0x0C2CB0E0;

constexpr float kFixedPointScale = 10000.0f;
// 0.001f rounded to float is 0x3A83126F; the game's constant is one ulp lower.
constexpr float kFractionThreshold = 0x1.0624dcp-10f;

// BIOS call through `vector` with the fixed selector in the last argument
// register and the first three argument registers as given.
uint32_t bios_call(uint32_t vector, uint32_t a, uint32_t b, uint32_t c, uint32_t selector) {
    return call_game<uint32_t>(load<uint32_t>(vector), a, b, c, selector);
}

}  // namespace

uint32_t gd_call_0(uint32_t a, uint32_t b) { return bios_call(kGdromVector, a, b, 0, 0); }
uint32_t gd_call_1(uint32_t a, uint32_t b) { return bios_call(kGdromVector, a, b, 0, 1); }
uint32_t gd_call_2(uint32_t a, uint32_t b) { return bios_call(kGdromVector, a, b, 0, 2); }
uint32_t gd_call_3(uint32_t a, uint32_t b) { return bios_call(kGdromVector, a, b, 0, 3); }
uint32_t gd_call_4(uint32_t a, uint32_t b) { return bios_call(kGdromVector, a, b, 0, 4); }
uint32_t system_call_0(uint32_t a, uint32_t b, uint32_t c) { return bios_call(kSystemVector, a, b, c, 0); }
uint32_t system_call_3(uint32_t a, uint32_t b, uint32_t c) { return bios_call(kSystemVector, a, b, c, 3); }
uint32_t flash_call_0(uint32_t a, uint32_t b, uint32_t c) { return bios_call(kFlashVector, a, b, c, 0); }
uint32_t flash_call_1(uint32_t a, uint32_t b, uint32_t c) { return bios_call(kFlashVector, a, b, c, 1); }
// The flash ROM write (offset, source, bytes): flash bits can only be cleared, so the bytes are ANDed into the
// flash. Returns the number of bytes written.
uint32_t flash_write(uint32_t offset, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kWrite = 2;
    return bios_call(kFlashVector, offset, source, bytes, kWrite);
}

// GD call 2, then always 1.
int gd_call_2_then_one(uint32_t a, uint32_t b) {
    gd_call_2(a, b);
    return 1;
}

// GD call 3 (made from a frame holding the return address), then always 1.
int gd_call_3_then_one(uint32_t a, uint32_t b) {
    constexpr uint32_t kGdCall3 = 0x0C02FD2C;
    GuestFrame frame(4);
    call_game<uint32_t>(kGdCall3, a, b);
    return 1;
}

// GD call 0 with arguments (24, 0); returns its result.
uint32_t gd_call_0_command_24() {
    constexpr uint32_t kGdCall0 = 0x0C02FCF0;
    constexpr uint32_t kCommand = 24;
    GuestFrame frame(4);
    return call_game<uint32_t>(kGdCall0, kCommand, 0u);
}

// Bits 8-9 of port D (the masked port D read shifted down).
uint32_t port_d_bits_8_9() {
    constexpr uint32_t kReadPortDMasked = 0x0C03ED0E;
    GuestFrame frame(4);
    return (call_game<uint32_t>(kReadPortDMasked) >> 8) & 3;
}

// 1 unless the drive check reports exactly 1.
int gd_drive_is_busy() {
    GuestFrame frame(4);  // pr
    return call_game<uint32_t>(kGdCheckDrive) == 1 ? 0 : 1;
}

// Calls the device object's function at +0x54 with the arguments as given;
// 0 when there is no device. (The argument registers are all forwarded.)
uint32_t device_call_54(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const uint32_t device = load<uint32_t>(kDeviceContextPointer);
    if (device == 0) return 0;
    return tail_call_game<uint32_t>(load<uint32_t>(device + kDeviceSlot54), a, b, c, d);
}

// Same for the function at +0x3C.
uint32_t device_call_3c(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const uint32_t device = load<uint32_t>(kDeviceContextPointer);
    if (device == 0) return 0;
    return tail_call_game<uint32_t>(load<uint32_t>(device + kDeviceSlot3C), a, b, c, d);
}

// Translates the last GD error code to the status pair at 0x0C362304: codes
// 9 and 26 give (0, -4), everything else (0, 0).
void gd_error_to_status() {
    const uint32_t code = load<uint32_t>(kGdErrorCode);
    const bool retry = code == kErrorCodeA || code == kErrorCodeB;
    store<uint32_t>(kErrorStatusWord, 0);
    store<uint32_t>(kErrorStatusCode, retry ? static_cast<uint32_t>(kErrorStatusRetry) : 0u);
}

// Raises the fatal-error path once: when the device call reports 6 the
// flag is set; while it is set and the device state byte is not 4, the
// fatal handler runs and the flag is cleared again.
void fatal_check_drive_state() {
    GuestFrame frame(8);  // saved r13 and pr
    if (call_game<uint32_t>(kDeviceCall54) == kDeviceCall54Trigger) store<uint32_t>(kDriveErrorFlag, 1);
    if (load<uint32_t>(kDriveErrorFlag) == 0) return;
    if (load<uint8_t>(kDeviceStateByte) == kDeviceStateOk) return;
    call_game<void>(kFatalError, 0u, 0u);
    store<uint32_t>(kDriveErrorFlag, 0);
}

// Reads timer counter 0 and remembers it.
uint32_t timer_sample() {
    GuestFrame frame(4);  // pr
    const uint32_t value = call_game<uint32_t>(kTimerRead);
    store<uint32_t>(kTimerSample, value);
    return value;
}

// Flushes the frame, then runs the frame finisher (whose argument registers
// are whatever the flush left, i.e. none are passed).
uint32_t frame_flush_and_finish() {
    {
        GuestFrame frame(4);  // pr
        call_game<void>(kFrameFlush);
    }
    return tail_call_game<uint32_t>(kFrameFinish);
}

// Flushes and finishes the frame, resets the timer (the reset helper is a
// jump into 0x0C04B44C with 0x0C1AC130 in the first argument); returns 0.
int frame_flush_and_reset_timer() {
    GuestFrame frame(4);  // pr
    frame_flush_and_finish();
    call_game<uint32_t>(kTimerResetTarget, kTimerResetArgument);
    return 0;
}

// Tail-jumps into 0x0C04B44C with 0x0C1AC130 as its record (it fills that record from tables) and returns
// its result. Called once a frame.
uint32_t reset_timer_record() { return tail_call_game<uint32_t>(kTimerResetTarget, kTimerResetArgument); }

// Calls the TA-guarded helper (0x0C022FA4) with the arguments as given.
uint32_t ta_guarded_call(uint32_t a, uint32_t b) {
    GuestFrame frame(4);  // pr
    return call_game<uint32_t>(kTaGuarded, a, b);
}

// Forwards to the byte-compare helper with all argument registers.
uint32_t compare_memory_forward(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    GuestFrame frame(4);  // pr
    return call_game<uint32_t>(kMemCompareHelper, a, b, c, d);
}

// Applies texture attributes to a chain of 80-byte model parts (0x0C03B560) with no attribute table and no
// flags: a plain branch into it with the second and third arguments cleared.
uint32_t apply_part_attributes(uint32_t head) {
    constexpr uint32_t kApplyPartAttributes = 0x0C03B560;
    return call_game<uint32_t>(kApplyPartAttributes, head, 0u, 0u);
}

// Releases the texture slots and indices of a model's parts (0x0C03B650) with its second and third
// arguments cleared: a plain branch into it in the original.
uint32_t release_part_textures(uint32_t model) {
    constexpr uint32_t kReleasePartTextures = 0x0C03B650;
    return call_game<uint32_t>(kReleasePartTextures, model, 0u, 0u);
}

// Runs the block parser repeatedly until it leaves a zero cursor; returns the
// OR of all results. The parser gets (a, b, cursor, &cursor) and a zero fifth
// argument on the stack.
uint32_t parse_blocks(uint32_t a, uint32_t b) {
    GuestFrame frame(24);  // saved r13, r14 and pr, and three local words: a at +8, b at +4, the cursor at +0
    store<uint32_t>(frame[8], a);
    store<uint32_t>(frame[4], b);
    store<uint32_t>(frame[0], 0);
    uint32_t result = 0;
    do {
        PushedWords pushed{0};
        result |= call_game<uint32_t>(kParseBlock, load<uint32_t>(frame[8]), load<uint32_t>(frame[4]),
                                      load<uint32_t>(frame[0]), frame[0]);
    } while (load<uint32_t>(frame[0]) != 0);
    return result;
}

// The system information block the BIOS fills at 8C000068 (sysinfo call 0): 13 bytes from the flash, of which
// +8/+9 (8C000070) are replaced here by the two flash bytes at 0x1A05E - unless those are both 0xFF (erased) or
// the flash read fails. The written bytes are purged from the data cache. Returns sysinfo call 0's result.
uint32_t sys_bios_read_info(uint32_t argument) {
    constexpr uint32_t kSysInfoInit = 0x0C036EF0;   // sys_bios_call_0
    constexpr uint32_t kFlashRead = 0x0C03F364;     // bios_call_index1(flash offset, destination, bytes)
    constexpr uint32_t kCachePurge = 0x0C051CA6;    // (address, bytes)
    constexpr uint32_t kFlashOffset = 0x0001A05E, kBytes = 2;
    constexpr uint32_t kInfoBytes = 0x8C000070;
    constexpr uint8_t kErased = 0xFF;
    GuestFrame frame(20);   // return address and four locals; the flash bytes land at +4
    const uint32_t bytes = frame[4];
    const uint32_t result = call_game<uint32_t>(kSysInfoInit, argument);
    if (call_game<uint32_t>(kFlashRead, kFlashOffset, bytes, kBytes) == 0 &&
        (load<uint8_t>(bytes) != kErased || load<uint8_t>(bytes + 1) != kErased)) {
        store<int8_t>(kInfoBytes, load<int8_t>(bytes));
        store<int8_t>(kInfoBytes + 1, load<int8_t>(bytes + 1));
        call_game(kCachePurge, kInfoBytes, kBytes);
    }
    return result;
}

// The digit at +12 of the system information block (sysinfo call 3 returns its address), '0'..'3' as 0..3 and
// anything else as 0, after refreshing the block with sys_bios_read_info(0).
int32_t sys_info_digit_index() {
    constexpr uint32_t kReadInfo = 0x0C036E74;      // sys_bios_read_info
    constexpr uint32_t kSysInfoAddress = 0x0C036F18;   // sys_bios_call_3: the block's address (no arguments read)
    constexpr uint32_t kDigit = 12;
    GuestFrame frame(4);   // return address
    call_game(kReadInfo, 0u);
    const int8_t digit = load<int8_t>(call_game<uint32_t>(kSysInfoAddress) + kDigit);
    return digit >= '1' && digit <= '3' ? digit - '0' : 0;
}

void clear_misc_word() { store<uint32_t>(kMiscWord, 0); }

// Ratio a / b in whole units, rounded up when the remainder exceeds a small
// threshold: both values are scaled by 10000 and truncated, divided as
// floats, and one is added when the exact quotient is more than 0.001 above
// the integer quotient.
int ratio_round_up(float a, float b) {
    const float scaled_a = a * kFixedPointScale;
    const float scaled_b = b * kFixedPointScale;
    const float exact = scaled_a / scaled_b;
    const int32_t numerator = static_cast<int32_t>(op_ftrc(scaled_a));
    const int32_t denominator = static_cast<int32_t>(op_ftrc(scaled_b));
    const int32_t quotient =
        static_cast<int32_t>(op_ftrc(static_cast<float>(numerator) / static_cast<float>(denominator)));
    const float remainder = exact - static_cast<float>(quotient);
    return quotient + (remainder > kFractionThreshold ? 1 : 0);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02FCF0, gd_bios_call_0, game::engine::gd_call_0)
VS2_GAME_FUNCTION(0x0C02FD04, gd_bios_call_1, game::engine::gd_call_1)
VS2_GAME_FUNCTION(0x0C02FD18, gd_bios_call_2, game::engine::gd_call_2)
VS2_GAME_FUNCTION(0x0C02FD40, gd_check_drive, game::engine::gd_call_4)
VS2_GAME_FUNCTION(0x0C0302FA, gd_bios_call_2_ret1, game::engine::gd_call_2_then_one)
VS2_GAME_FUNCTION(0x0C036F18, sys_bios_call_3, game::engine::system_call_3)
VS2_GAME_FUNCTION(0x0C03F350, bios_call_index0, game::engine::flash_call_0)
VS2_GAME_FUNCTION(0x0C03F364, bios_call_index1, game::engine::flash_call_1)
VS2_GAME_FUNCTION(0x0C03F378, bios_flash_write, game::engine::flash_write)
VS2_GAME_FUNCTION(0x0C030220, gd_drive_is_busy, game::engine::gd_drive_is_busy)
VS2_GAME_FUNCTION(0x0C021EE8, gd_dev_call_54, game::engine::device_call_54)
VS2_GAME_FUNCTION(0x0C021E32, gd_dev_call_3c, game::engine::device_call_3c)
VS2_GAME_FUNCTION(0x0C1224E4, gd_error_to_status, game::engine::gd_error_to_status)
VS2_GAME_FUNCTION(0x0C10D9B8, fatal_check_drive_state, game::engine::fatal_check_drive_state)
VS2_GAME_FUNCTION(0x0C026A30, timer_sample, game::engine::timer_sample)
VS2_GAME_FUNCTION(0x0C1259A0, gfx_flush_and_finish, game::engine::frame_flush_and_finish)
VS2_GAME_FUNCTION(0x0C122468, gfx_flush_and_reset_timer, game::engine::frame_flush_and_reset_timer)
VS2_GAME_FUNCTION(0x0C1220D2, ta_guarded_call, game::engine::ta_guarded_call)
VS2_GAME_FUNCTION(0x0C02FCC8, util_fill_record_wrap, game::engine::compare_memory_forward)
VS2_GAME_FUNCTION(0x0C03B4D0, asset_parse_wrap_until_cursor_zero, game::engine::parse_blocks)
VS2_GAME_FUNCTION(0x0C0EF106, player_action_latch_word_clear, game::engine::clear_misc_word)
VS2_GAME_FUNCTION(0x0C109E6A, ratio_round_up, game::engine::ratio_round_up)
VS2_GAME_FUNCTION(0x0C0267D0, engine_reset_timer_record, game::engine::reset_timer_record)
VS2_GAME_FUNCTION(0x0C03B630, gfx_apply_part_attributes, game::engine::apply_part_attributes)
VS2_GAME_FUNCTION(0x0C03B7A0, gfx_release_part_textures, game::engine::release_part_textures)
VS2_GAME_FUNCTION(0x0C02FD2C, gd_bios_call_3, game::engine::gd_call_3)
VS2_GAME_FUNCTION(0x0C036EF0, sys_bios_call_0, game::engine::system_call_0)
VS2_GAME_FUNCTION(0x0C03000C, gd_bios_call_3_ret1, game::engine::gd_call_3_then_one)
VS2_GAME_FUNCTION(0x0C0301EC, gd_bios_call_0_wrap, game::engine::gd_call_0_command_24)
VS2_GAME_FUNCTION(0x0C03ECFC, engine_port_d_bits_8_9, game::engine::port_d_bits_8_9)
VS2_GAME_FUNCTION(0x0C036E74, sys_bios_read_info, game::engine::sys_bios_read_info)
VS2_GAME_FUNCTION(0x0C032454, sys_info_digit_index, game::engine::sys_info_digit_index)
