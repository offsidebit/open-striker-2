// Building the image of a memory-card (VMS) save file from a description of its parts: the
// 128-byte header with the texts shown in the card menu, the icon palette and bitmaps, an
// optional eye-catch picture and the game data, padded to whole 512-byte blocks.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

// What the caller fills in: texts, pointers to the graphics and to the data.
class BackupFileInfo : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t menu_text() const { return at(0); }        // up to 16 characters, NUL-terminated
    uint32_t file_text() const { return at(18); }       // up to 32 characters
    uint32_t game_name() const { return at(52); }       // up to 16 characters
    uint32_t palette() const { return load<uint32_t>(at(68)); }      // 16 colours, 32 bytes
    uint32_t icons() const { return load<uint32_t>(at(72)); }        // icon bitmaps
    int16_t icon_count() const { return load<int16_t>(at(76)); }     // 1..3
    int16_t animation_speed() const { return load<int16_t>(at(78)); }
    uint32_t eyecatch() const { return load<uint32_t>(at(80)); }     // eye-catch picture
    int16_t eyecatch_type() const { return load<int16_t>(at(84)); }  // 0 (none)..3
    uint32_t data() const { return load<uint32_t>(at(88)); }
    uint32_t data_size() const { return load<uint32_t>(at(92)); }
};

// The file image header (the layout the card's file menu reads).
constexpr uint32_t kMenuText = 0, kMenuTextLength = 16;
constexpr uint32_t kFileText = 16, kFileTextLength = 32;
constexpr uint32_t kGameName = 48, kGameNameLength = 16;
constexpr uint32_t kIconCount = 64;       // halfword
constexpr uint32_t kAnimationSpeed = 66;  // halfword
constexpr uint32_t kEyecatchType = 68;    // halfword
constexpr uint32_t kCrc = 70;             // halfword
constexpr uint32_t kDataSize = 72;        // word
constexpr uint32_t kClearedBytes = 96;
constexpr uint32_t kPalette = 96, kPaletteBytes = 32;
constexpr uint32_t kHeaderBytes = 128;    // the icon bitmaps start here

constexpr uint32_t kIconBytesByCount = 0x0C18A588;      // words: bitmap bytes for 0..3 icons
constexpr uint32_t kEyecatchBytesByType = 0x0C18A598;  // words: picture bytes for types 0..3
constexpr uint32_t kTableIndexMask = 3;
constexpr uint32_t kMaxIcons = 3, kMaxEyecatchType = 3;

constexpr uint32_t kBlockBytes = 512;
constexpr int kBlockShift = 9;
constexpr int32_t kInvalidInfo = -256;
constexpr uint8_t kSpace = ' ';

constexpr uint32_t kMemSet = 0x0C03CE68;   // mem_set_bytes(destination, value, count)
constexpr uint32_t kMemCopy = 0x0C03CDA8;  // memcpy(destination, source, count)
constexpr uint32_t kCalcCrc = 0x0C023758;  // buCalcCRC(data, length)
constexpr uint32_t kFrameBytes = 44;       // seven saved registers, pr and three locals

// Copies a NUL-terminated text of at most `limit` characters (the terminator is not copied).
void copy_text(uint32_t source, uint32_t destination, int32_t limit) {
    for (int32_t i = 0; load<int8_t>(source) != 0;) {
        store<int8_t>(destination++, load<int8_t>(source++));
        if (++i >= limit) break;
    }
}

}  // namespace

// Builds the file image at `image` and returns its size in blocks, or -256 when the description
// is incomplete (no icon, too many icons, an unknown eye-catch type or a missing picture).
int32_t vmu_make_backup_file_image(uint32_t image, uint32_t info_address) {
    const BackupFileInfo info(info_address);
    if (info.icon_count() == 0) return kInvalidInfo;
    if (static_cast<uint16_t>(info.icon_count()) > kMaxIcons) return kInvalidInfo;
    if (static_cast<uint16_t>(info.eyecatch_type()) > kMaxEyecatchType) return kInvalidInfo;
    if (info.palette() == 0 || info.icons() == 0) return kInvalidInfo;
    if (info.eyecatch_type() != 0 && info.eyecatch() == 0) return kInvalidInfo;

    GuestFrame frame(kFrameBytes);
    call_game(kMemSet, image, 0, kClearedBytes);
    call_game(kMemSet, image + kMenuText, kSpace, kMenuTextLength);
    call_game(kMemSet, image + kFileText, kSpace, kFileTextLength);
    call_game(kMemSet, image + kGameName, 0, kGameNameLength);
    copy_text(info.menu_text(), image + kMenuText, kMenuTextLength);
    copy_text(info.file_text(), image + kFileText, kFileTextLength);
    copy_text(info.game_name(), image + kGameName, kGameNameLength);

    const uint32_t icon_bytes =
        load<uint32_t>(kIconBytesByCount + 4 * (static_cast<uint16_t>(info.icon_count()) & kTableIndexMask));
    const uint32_t eyecatch_bytes =
        load<uint32_t>(kEyecatchBytesByType + 4 * (static_cast<uint16_t>(info.eyecatch_type()) & kTableIndexMask));
    const uint32_t data_size = info.data_size();
    store<uint16_t>(image + kAnimationSpeed, static_cast<uint16_t>(info.animation_speed()));
    store<uint16_t>(image + kIconCount, static_cast<uint16_t>(info.icon_count()));
    const uint32_t total = data_size + (icon_bytes + eyecatch_bytes) + kHeaderBytes;

    // The parts follow each other: header, icons, eye-catch, data. A missing part has offset 0.
    uint32_t eyecatch_offset = 0;
    if (info.eyecatch_type() == 0 || info.eyecatch() == 0) {
        store<uint16_t>(image + kEyecatchType, 0);
    } else {
        store<uint16_t>(image + kEyecatchType, static_cast<uint16_t>(info.eyecatch_type()));
        eyecatch_offset = kHeaderBytes + icon_bytes;
    }
    uint32_t data_offset = 0;
    if (info.data_size() == 0 || info.data() == 0) {
        store<uint32_t>(image + kDataSize, 0);
    } else {
        store<uint32_t>(image + kDataSize, info.data_size());
        data_offset = kHeaderBytes + icon_bytes + eyecatch_bytes;
    }

    if (icon_bytes != 0) {
        call_game(kMemCopy, image + kPalette, info.palette(), kPaletteBytes);
        call_game(kMemCopy, image + kHeaderBytes, info.icons(), icon_bytes);
    }
    if (eyecatch_bytes != 0) call_game(kMemCopy, image + eyecatch_offset, info.eyecatch(), eyecatch_bytes);
    if (info.data_size() != 0) call_game(kMemCopy, image + data_offset, info.data(), info.data_size());

    // Pad the last block with zeros; the CRC covers the whole unpadded image.
    const uint32_t partial = total & (kBlockBytes - 1);
    if (partial != 0) call_game(kMemSet, image + total, 0, kBlockBytes - partial);
    store<uint16_t>(image + kCrc, call_game<uint16_t>(kCalcCrc, image, total));
    return static_cast<int32_t>((total >> kBlockShift) + (partial != 0 ? 1 : 0));
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0233C0, vmu_make_backup_file_image, game::save::vmu_make_backup_file_image)
