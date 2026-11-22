// The save image of the statistics block (0C2DB4B4 + 56, see save_block.cpp) and its backup copy at 0C2D8338.
//
// The image is kept encoded (util_copy_words_shift16 spreads its 4448 halfwords over words, util_copy_words_shr16
// packs them back). Committing re-stamps the CRC and refreshes the backup; validating and recovering fall back to
// the backup, or to a fresh image, when the CRC (or the magic word) does not match.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kStatsBlock = 0x0C2DB4B4;
constexpr uint32_t kImage = kStatsBlock + 56;
constexpr uint32_t kImageCrc = kStatsBlock + 60;    // u16
constexpr uint32_t kImageSeed = kStatsBlock + 68;   // word: random seed at the time of the commit
constexpr uint32_t kBackup = 0x0C2D8338;            // a plain copy of the image
constexpr uint32_t kBackupCrc = kBackup + 4;        // u16
constexpr uint32_t kImageBytes = 2224;
constexpr uint32_t kImageMagic = 0x32004771;
constexpr uint32_t kEncodedHalfwords = 4448;

constexpr uint32_t kCommitCountNormal = 96;         // words of the block, by commit kind
constexpr uint32_t kCommitCountOther = 100;
constexpr uint32_t kCommitCountAll = 108;
constexpr uint32_t kCommitCounterB = 112;

constexpr uint32_t kRandomSeed = 0x0C2CB0E8;        // word

constexpr uint32_t kImageCrcOf = 0x0C0768C0;        // util_crc16_block(image) -> CRC
constexpr uint32_t kResetImage = 0x0C076ADC;        // save_reset_block()
constexpr uint32_t kEncode = 0x0C0F92A4;            // util_copy_words_shift16(image, 0, halfwords)
constexpr uint32_t kDecode = 0x0C0F92C0;            // util_copy_words_shr16(image, 0, halfwords)
constexpr uint32_t kReadClock = 0x0C023806;         // rtc_get_datetime(&date)
constexpr uint32_t kRandomSetSeed = 0x0C0275C0;     // rand_seed(seed)
constexpr uint32_t kRandomNext = 0x0C027580;        // rand_next() -> 15-bit value

uint32_t crc_of(uint32_t image) { return call_game<uint32_t>(kImageCrcOf, image); }

// Re-stamps the image's seed and CRC and copies it to the backup.
void stamp_and_back_up() {
    store<uint32_t>(kImageSeed, load<uint32_t>(kRandomSeed));
    store<uint16_t>(kImageCrc, static_cast<uint16_t>(crc_of(kImage)));
    copy_words_unrolled(kBackup, kImage, kImageBytes);
}

uint32_t encode_image() { return call_game<uint32_t>(kEncode, kImage, 0, kEncodedHalfwords); }

// Keeps a CRC halfword in the frame word the original uses for it and compares it with a computed CRC.
bool crc_matches(uint32_t slot, uint32_t computed) {
    return load<uint16_t>(slot) == static_cast<uint16_t>(computed);
}

}  // namespace

// save_validate_block @0C0768EE: decodes the image and checks it; a bad image is replaced by a good backup (or
// reset) and re-encoded. Then seeds the random generator from the clock.
void validate_image() {
    const SavedMacl savedMacl;
    GuestFrame frame(40);   // four registers, pr, MACL and 16 bytes: a CRC halfword at +0, the date from +4
    call_game(kDecode, kImage, 0, kEncodedHalfwords);
    store<int16_t>(frame[0], load<int16_t>(kImageCrc));
    const uint32_t imageCrc = crc_of(kImage);
    if (!(load<uint32_t>(kImage) == kImageMagic && crc_matches(frame[0], imageCrc))) {
        store<int16_t>(frame[0], load<int16_t>(kBackupCrc));
        const uint32_t backupCrc = crc_of(kBackup);
        if (load<uint32_t>(kBackup) == kImageMagic && crc_matches(frame[0], backupCrc)) {
            copy_words_unrolled(kImage, kBackup, kImageBytes);
        } else {
            call_game(kResetImage);
        }
        stamp_and_back_up();
        encode_image();
    }

    // Seed: the date's halfword at +0 times its bytes +2..+6 (the original's mulu.w and mul.l chain).
    const uint32_t date = frame[4];
    call_game(kReadClock, date);
    uint32_t seed = multiply_u16(load<uint8_t>(date + 2), static_cast<uint32_t>(load<int16_t>(date)));
    for (uint32_t byte = 3; byte <= 6; ++byte) seed = multiply_32(load<uint8_t>(date + byte), seed);
    store<uint32_t>(frame[0], seed);
    call_game(kRandomSetSeed, seed);
    store<uint32_t>(kRandomSeed, call_game<uint32_t>(kRandomNext));
}

// save_recover_block @0C076A24: like the validation, on the decoded image and without the magic check; returns
// what the encoder leaves in the result register.
uint32_t recover_image() {
    GuestFrame frame(16);   // two registers, pr and a CRC halfword
    store<int16_t>(frame[0], load<int16_t>(kImageCrc));
    if (crc_matches(frame[0], crc_of(kImage))) {
        copy_words_unrolled(kBackup, kImage, kImageBytes);
    } else {
        store<int16_t>(frame[0], load<int16_t>(kBackupCrc));
        if (crc_matches(frame[0], crc_of(kBackup))) {
            copy_words_unrolled(kImage, kBackup, kImageBytes);
        } else {
            call_game(kResetImage);
        }
    }
    stamp_and_back_up();
    return encode_image();
}

// save_commit_block @0C076B42: counts the commit (by kind, and in two totals), stamps the image, refreshes the
// backup and encodes the image; returns what the encoder leaves in the result register.
uint32_t commit_image(uint8_t kind) {
    GuestFrame frame(8);   // r13 and pr
    const uint32_t counter = kStatsBlock + (kind != 0 ? kCommitCountOther : kCommitCountNormal);
    store<uint32_t>(counter, load<uint32_t>(counter) + 1);
    store<uint32_t>(kStatsBlock + kCommitCountAll, load<uint32_t>(kStatsBlock + kCommitCountAll) + 1);
    store<uint32_t>(kStatsBlock + kCommitCounterB, load<uint32_t>(kStatsBlock + kCommitCounterB) + 1);
    stamp_and_back_up();
    return encode_image();
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0768EE, save_validate_block, game::save::validate_image)
VS2_GAME_FUNCTION(0x0C076A24, save_recover_block, game::save::recover_image)
VS2_GAME_FUNCTION(0x0C076B42, save_commit_block, game::save::commit_image)
