// The disc's Q subchannel: a 96-byte block of P-W subcode (one byte per subcode symbol, the Q bit is bit 6) is folded
// into the 12-byte Q record, checked with its CRC-16 (CCITT polynomial 0x1021, stored complemented in bytes 10-11)
// and decoded from BCD into the current track, index and positions.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCrcTable = 0x0C12A318;      // 256 signed halfwords (CRC-16/CCITT)
constexpr uint32_t kCrcUpdate = 0x0C02FE30;     // gd_subcode_crc16_update(crc, data, count)
constexpr uint32_t kQCrcCheck = 0x0C02FE6A;     // gd_subcode_q_crc_check(record, check)
constexpr uint32_t kBcdToBinary = 0x0C02FE98;   // engine_nibble_index_from_byte(byte): BCD byte to binary
constexpr uint32_t kMsfToFrames = 0x0C02FEB2;   // gd_bcd_msf_to_frames(msf)

// A byte of the record, sign-extended as the original's mov.b loads it.
uint32_t signed_byte(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }

uint32_t bcd_to_binary(uint32_t address) { return call_game<uint32_t>(kBcdToBinary, signed_byte(address)); }

}  // namespace

// engine_crc16_update_bytes: CRC-16, MSB first, of `count` bytes at `data` continuing from `crc`. Only the low 16
// bits of `crc` are used; the result is the last table entry (sign-extended) XORed into the shifted CRC, so its
// upper bits can be set.
uint32_t subcode_crc16_update(uint32_t crc, uint32_t data, int32_t count) {
    constexpr uint32_t kHighByte = 0xFF00;
    while (count > 0) {
        --count;
        loop_back_edge(0x0C02FE3E);
        const uint32_t current = crc & 0xFFFF;
        const uint32_t index = ((current >> 8) & 0xFF) ^ load<uint8_t>(data++);
        const uint32_t entry = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kCrcTable + 2 * index)));
        crc = ((current << 8) & kHighByte) ^ entry;
    }
    return crc;
}

// engine_crc16_verify_block: 0 when the CRC-16 of the 10 bytes of the Q record at `record` is the complement of
// `check` (its low 16 bits), else -1.
int32_t subcode_q_crc_check(uint32_t record, uint32_t check) {
    constexpr int32_t kRecordBytes = 10;
    GuestFrame frame(12);   // saved pr and 8 bytes of locals
    const uint32_t crc = call_game<uint32_t>(kCrcUpdate, 0u, record, kRecordBytes);
    return (check & 0xFFFF) == (~crc & 0xFFFF) ? 0 : -1;
}

// engine_index_from_three_bytes: the BCD minutes, seconds and frames at `msf` as a frame count,
// (minutes * 60 + seconds) * 75 + frames. MACL is saved and restored around it, as the original does.
uint32_t bcd_msf_to_frames(uint32_t msf) {
    constexpr uint32_t kSecondsPerMinute = 60, kFramesPerSecond = 75;
    SavedMacl savedMacl;
    GuestFrame frame(20);   // saved r14, pr, macl and 8 bytes of locals
    const uint32_t minutes = bcd_to_binary(msf);
    const uint32_t seconds = bcd_to_binary(msf + 1);
    const uint32_t frames = bcd_to_binary(msf + 2);
    return multiply_32(multiply_32(minutes, kSecondsPerMinute) + seconds, kFramesPerSecond) + frames;
}

// engine_decode_record_with_header: decodes the subcode block at `block` (4 header bytes, then 96 subcode bytes)
// into `position` (six words: track, relative minutes, seconds and frames, the absolute position in frames with the
// control/ADR byte in its top 8 bits, and the index). Returns 0, or -1 when header byte 0 is not 0, -2 when header
// bytes 2-3 (a big-endian sum of signed bytes) are not 100, -5 when the Q record is not a position record (ADR 1)
// and -3 when its CRC does not match.
int32_t decode_subcode_q(uint32_t block, uint32_t position) {
    constexpr int32_t kRecordBytes = 12, kTopBit = 7, kQBitShift = 6;
    constexpr uint32_t kQBit = 0x40;
    constexpr uint32_t kExpectedHeader = 100;
    constexpr uint32_t kAdrMask = 15, kAdrPosition = 1;
    if (load<int8_t>(block) != 0) return -1;
    if (static_cast<uint32_t>(load<int8_t>(block + 2)) * 256 + static_cast<uint32_t>(load<int8_t>(block + 3)) !=
        kExpectedHeader)
        return -2;
    // Saved r8..r14 and pr, then 28 bytes of locals: +4..+15 a cleared scratch record, +16..+27 the Q record.
    GuestFrame frame(60);
    const uint32_t scratch = frame[4], record = frame[16];
    uint32_t symbol = block + 4;
    for (int32_t byte = 0; byte < kRecordBytes; ++byte) {
        loop_back_edge(0x0C02FF32);
        store<uint8_t>(scratch + byte, 0);
        store<uint8_t>(record + byte, 0);
        for (int32_t bit = kTopBit;;) {
            const uint32_t q = signed_byte(symbol++) & kQBit;
            const uint32_t shifted = bit == kTopBit ? q << 1 : q >> (kQBitShift - bit);
            store<uint8_t>(record + byte, static_cast<uint8_t>(signed_byte(record + byte) | shifted));
            if (--bit < 0) break;
            loop_back_edge(0x0C02FF42);
        }
        if ((signed_byte(record) & kAdrMask) != kAdrPosition) return -5;
    }
    const uint32_t check = static_cast<uint32_t>(load<uint8_t>(record + 10)) << 8 | load<uint8_t>(record + 11);
    if (call_game<int32_t>(kQCrcCheck, record, check) != 0) return -3;
    store<uint32_t>(position + 0, bcd_to_binary(record + 1));
    store<uint32_t>(position + 4, bcd_to_binary(record + 3));
    store<uint32_t>(position + 8, bcd_to_binary(record + 4));
    store<uint32_t>(position + 12, bcd_to_binary(record + 5));
    store<uint32_t>(frame[0], record);
    const uint32_t control = signed_byte(record) << 24;
    uint32_t frames;
    {
        PushedWords pushed{control};
        frames = call_game<uint32_t>(kMsfToFrames, record + 7);
    }
    store<uint32_t>(position + 16, frames | control);
    store<uint32_t>(position + 20, bcd_to_binary(record + 2));
    return 0;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02FE30, engine_crc16_update_bytes, game::engine::subcode_crc16_update)
VS2_GAME_FUNCTION(0x0C02FE6A, engine_crc16_verify_block, game::engine::subcode_q_crc_check)
VS2_GAME_FUNCTION(0x0C02FEB2, engine_index_from_three_bytes, game::engine::bcd_msf_to_frames)
VS2_GAME_FUNCTION(0x0C02FEEC, engine_decode_record_with_header, game::engine::decode_subcode_q)
