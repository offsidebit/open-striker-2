// Calls into the BIOS and the disc/device layer, plus small engine routines
// that wrap other game functions.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "last_float.h"

namespace vs2::game::engine {
namespace {

// BIOS entry points are reached through words of the BIOS vector area.
constexpr uint32_t kSystemVector = 0x8C0000B0;  // r7 = 3
constexpr uint32_t kFlashVector = 0x8C0000B8;   // flash ROM; r7 = 0 info, 1 read, 2 write


constexpr uint32_t kGdErrorCode = 0x0C1AA84C;           // word read by gd_get_error_code
constexpr uint32_t kErrorStatusWord = 0x0C362304;
constexpr uint32_t kErrorStatusCode = 0x0C362308;
constexpr int32_t kErrorStatusRetry = -4;
constexpr uint32_t kErrorCodeA = 9;
constexpr uint32_t kErrorCodeB = 26;

constexpr uint32_t kDriveErrorFlag = 0x0C1A0230;        // word: set once the fatal path has been requested
constexpr uint32_t kDeviceStateByte = 0x0C345FA7;
constexpr uint32_t kDeviceStateOk = 4;
constexpr uint32_t kDeviceCall54Trigger = 6;

constexpr uint32_t kTimerSample = 0x0C1AC200;
constexpr uint32_t kTimerResetArgument = 0x0C1AC130;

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

uint32_t system_info_init() { return bios_call(kSystemVector, 0, 0, 0, 0); }
uint32_t system_info_block() { return bios_call(kSystemVector, 0, 0, 0, 3); }   // its address
// Writes the partition's {offset, size} to `out`.
uint32_t flash_info(uint32_t partition, uint32_t out) { return bios_call(kFlashVector, partition, out, 0, 0); }
uint32_t flash_call_1(uint32_t a, uint32_t b, uint32_t c) { return bios_call(kFlashVector, a, b, c, 1); }
// The flash ROM write (offset, source, bytes): flash bits can only be cleared, so the bytes are ANDed into the
// flash. Returns the number of bytes written.
uint32_t flash_write(uint32_t offset, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kWrite = 2;
    return bios_call(kFlashVector, offset, source, bytes, kWrite);
}

// Bits 8-9 of port D (the masked port D read shifted down).
uint32_t port_d_bits_8_9() {
    return (call::engine_read_port_d_masked() >> 8) & 3;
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
    if (call::gd_dev_call_54() == kDeviceCall54Trigger) store<uint32_t>(kDriveErrorFlag, 1);
    if (load<uint32_t>(kDriveErrorFlag) == 0) return;
    if (load<uint8_t>(kDeviceStateByte) == kDeviceStateOk) return;
    call::fatal_error(0u, 0u);
    store<uint32_t>(kDriveErrorFlag, 0);
}

// Reads timer counter 0 and remembers it.
uint32_t timer_sample() {
    const uint32_t value = call::timer_read_tcnt0();
    store<uint32_t>(kTimerSample, value);
    return value;
}

// Flushes the frame, then runs the frame finisher (whose argument registers
// are whatever the flush left, i.e. none are passed).
void frame_flush_and_finish() {
    call::gfx_flush_frame();
    call::maple_map_status_code_full.tail();
}

// Flushes and finishes the frame, resets the timer (the reset helper is a
// jump into 0x0C04B44C with 0x0C1AC130 in the first argument); returns 0.
int frame_flush_and_reset_timer() {
    frame_flush_and_finish();
    call::gfx_init_render_state_table(kTimerResetArgument);
    return 0;
}

// Tail-jumps into 0x0C04B44C with 0x0C1AC130 as its record (it fills that record from tables) and returns
// its result. Called once a frame.
uint32_t reset_timer_record() { return call::gfx_init_render_state_table.tail(kTimerResetArgument); }

// Calls the TA-guarded helper (0x0C022FA4) with the arguments as given.
uint32_t ta_guarded_call(uint32_t a, uint32_t b) {
    return static_cast<uint32_t>(call::vmu_find_file_unless_busy(a, b));
}

int32_t compare_strings(uint32_t a, uint32_t b) {
    return call::strcmp(a, b);
}

// Applies texture attributes to a chain of 80-byte model parts (0x0C03B560) with no attribute table and no
// flags: a plain branch into it with the second and third arguments cleared.
uint32_t apply_part_attributes(uint32_t head) {
    return call::tex_apply_default_attr_slot(head, 0u, 0u);
}

// Releases the texture slots and indices of a model's parts (0x0C03B650) with its second and third
// arguments cleared: a plain branch into it in the original.
uint32_t release_part_textures(uint32_t model) {
    return call::tex_free_slot_index_range(model, 0u, 0u);
}

// Runs the block parser repeatedly until it leaves a zero cursor; returns the
// OR of all results. The parser gets (a, b, cursor, &cursor, 0).
uint32_t parse_blocks(uint32_t a, uint32_t b) {
    uint32_t resume = 0;
    uint32_t result = 0;
    do {
        result |= static_cast<uint32_t>(call::tex_load_part_textures(
            a, b, resume, resume, 0));
    } while (resume != 0);
    return result;
}

// The system information block the BIOS fills at 8C000068 (sysinfo call 0): 13 bytes from the flash, of which
// +8/+9 (8C000070) are replaced here by the two flash bytes at 0x1A05E - unless those are both 0xFF (erased) or
// the flash read fails. The written bytes are purged from the data cache. Returns sysinfo call 0's result.
uint32_t sys_bios_read_info() {
    constexpr uint32_t kCachePurge = 0x0C051CA6;    // (address, bytes)
    constexpr uint32_t kFlashOffset = 0x0001A05E, kBytes = 2;
    constexpr uint32_t kInfoBytes = 0x8C000070;
    constexpr uint8_t kErased = 0xFF;
    GuestFrame frame(20);   // return address and four locals; the flash bytes land at +4
    const uint32_t bytes = frame[4];
    const uint32_t result = call::sys_bios_call_0();
    if (call::bios_call_index1(kFlashOffset, bytes, kBytes) == 0 &&
        (load<uint8_t>(bytes) != kErased || load<uint8_t>(bytes + 1) != kErased)) {
        store<int8_t>(kInfoBytes, load<int8_t>(bytes));
        store<int8_t>(kInfoBytes + 1, load<int8_t>(bytes + 1));
        call_game(kCachePurge, kInfoBytes, kBytes);
    }
    return result;
}

// The digit at +12 of the system information block (sysinfo call 3 returns its address), '0'..'3' as 0..3 and
// anything else as 0, after refreshing the block with sys_bios_read_info.
int32_t sys_info_digit_index() {
    constexpr uint32_t kDigit = 12;
    call::sys_bios_read_info();
    const int8_t digit = load<int8_t>(call::sys_bios_call_3() + kDigit);
    return digit >= '1' && digit <= '3' ? digit - '0' : 0;
}

void clear_misc_word() { store<uint32_t>(kMiscWord, 0); }

// Ratio a / b in whole units, rounded up when the remainder exceeds a small
// threshold: both values are scaled by 10000 and truncated, divided as
// floats, and one is added when the exact quotient is more than 0.001 above
// the integer quotient.
int ratio_round_up(float a, float b) {
    set_last_float(a);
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

VS2_GAME_FUNCTION(0x0C036F18, sys_bios_call_3, game::engine::system_info_block)
VS2_GAME_FUNCTION(0x0C03F350, bios_call_index0, game::engine::flash_info)
VS2_GAME_FUNCTION(0x0C03F364, bios_call_index1, game::engine::flash_call_1)
VS2_GAME_FUNCTION(0x0C03F378, bios_flash_write, game::engine::flash_write)
VS2_GAME_FUNCTION(0x0C1224E4, gd_error_to_status, game::engine::gd_error_to_status)
VS2_GAME_FUNCTION(0x0C10D9B8, fatal_check_drive_state, game::engine::fatal_check_drive_state)
VS2_GAME_FUNCTION(0x0C026A30, timer_sample, game::engine::timer_sample)
VS2_GAME_FUNCTION(0x0C1259A0, gfx_flush_and_finish, game::engine::frame_flush_and_finish)
VS2_GAME_FUNCTION(0x0C122468, gfx_flush_and_reset_timer, game::engine::frame_flush_and_reset_timer)
VS2_GAME_FUNCTION(0x0C1220D2, ta_guarded_call, game::engine::ta_guarded_call)
VS2_GAME_FUNCTION(0x0C02FCC8, util_fill_record_wrap, game::engine::compare_strings)
VS2_GAME_FUNCTION(0x0C03B4D0, asset_parse_wrap_until_cursor_zero, game::engine::parse_blocks)
VS2_GAME_FUNCTION(0x0C0EF106, player_action_latch_word_clear, game::engine::clear_misc_word)
VS2_GAME_FUNCTION(0x0C109E6A, ratio_round_up, game::engine::ratio_round_up)
VS2_GAME_FUNCTION(0x0C0267D0, engine_reset_timer_record, game::engine::reset_timer_record)
VS2_GAME_FUNCTION(0x0C03B630, gfx_apply_part_attributes, game::engine::apply_part_attributes)
VS2_GAME_FUNCTION(0x0C03B7A0, gfx_release_part_textures, game::engine::release_part_textures)
VS2_GAME_FUNCTION(0x0C036EF0, sys_bios_call_0, game::engine::system_info_init)
VS2_GAME_FUNCTION(0x0C03ECFC, engine_port_d_bits_8_9, game::engine::port_d_bits_8_9)
VS2_GAME_FUNCTION(0x0C036E74, sys_bios_read_info, game::engine::sys_bios_read_info)
VS2_GAME_FUNCTION(0x0C032454, sys_info_digit_index, game::engine::sys_info_digit_index)
