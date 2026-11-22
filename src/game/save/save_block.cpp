// The save image inside the game's statistics block (0x0C2DB4B4): from +56, a magic word, a CRC-16 halfword
// and 2216 bytes of data (2224 bytes in all).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kStatsBlock = 0x0C2DB4B4;
constexpr uint32_t kImageOffset = 56;               // the save image within the block
constexpr uint32_t kImageBytes = 2224;
constexpr uint32_t kImageMagic = 0x32004771;
constexpr uint32_t kImageDataOffset = 8;            // CRC-covered data, from the image start
constexpr int32_t kImageDataBytes = 2216;
constexpr uint32_t kDefaultsOffset = 2152;          // 120 bytes of defaults are copied here on a reset
constexpr uint32_t kDefaults = 0x0C192820;
constexpr uint32_t kDefaultsBytes = 120;
constexpr uint32_t kCommitCounterA = 104;           // words of the block bumped before a commit
constexpr uint32_t kCommitCounterB = 112;

constexpr uint32_t kRandomSeed = 0x0C2CB0E8;        // cleared on a reset
constexpr uint32_t kCrcTable = 0x0C23ABC4;          // 256 halfwords, built at run time
constexpr uint32_t kCrcInitial = 0xFFFF;

constexpr uint32_t kFillWords = 0x0C10CD8E;         // mem_fill_u32(destination, value, bytes)
constexpr uint32_t kCopyWords = 0x0C10CDD0;         // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kAfterReset = 0x0C10A224;        // tail-called at the end of a reset
constexpr uint32_t kCommitBlock = 0x0C076B42;       // save_commit_block(kind)

}  // namespace

// CRC-16 of an image's 2216 data bytes, returned inverted (all 32 bits). As in the original, the data bytes
// are loaded sign-extended and the CRC register is not masked to 16 bits, so a byte of 0x80 or more indexes
// below the table and the high bits shift up unchanged.
uint32_t image_crc(uint32_t image) {
    uint32_t crc = kCrcInitial;
    uint32_t data = image + kImageDataOffset;
    for (int32_t left = kImageDataBytes - 1; left >= 0; --left, ++data) {
        const uint32_t byte = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(data)));
        const uint32_t index = ((crc >> 8) & 0xFF) ^ byte;
        crc = (crc << 8) ^ load<uint16_t>(kCrcTable + (index << 1));
    }
    return ~crc;
}

// Clears the random seed and the save image, writes the magic and the defaults, then runs the post-reset
// step (a tail jump in the original), returning its result.
uint32_t image_reset() {
    {
        constexpr uint32_t kSavedBytes = 8;
        GuestFrame frame(kSavedBytes);
        store<uint32_t>(kRandomSeed, 0);
        const uint32_t image = kStatsBlock + kImageOffset;
        call_game<void>(kFillWords, image, 0u, kImageBytes);
        store<uint32_t>(image, kImageMagic);
        call_game<void>(kCopyWords, kStatsBlock + kDefaultsOffset, kDefaults, kDefaultsBytes);
    }
    return tail_call_game<uint32_t>(kAfterReset);
}

// Bumps commit counter A, takes one from counter B (the commit adds it back) and commits; returns what the
// commit leaves in the result register. A plain branch into the commit in the original.
uint32_t bump_and_commit(uint32_t kind) {
    store<uint32_t>(kStatsBlock + kCommitCounterA, load<uint32_t>(kStatsBlock + kCommitCounterA) + 1);
    store<uint32_t>(kStatsBlock + kCommitCounterB, load<uint32_t>(kStatsBlock + kCommitCounterB) - 1);
    return call_game<uint32_t>(kCommitBlock, kind);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0768C0, util_crc16_block, game::save::image_crc)
VS2_GAME_FUNCTION(0x0C076ADC, save_reset_block, game::save::image_reset)
VS2_GAME_FUNCTION(0x0C076B9C, save_bump_and_commit, game::save::bump_and_commit)
