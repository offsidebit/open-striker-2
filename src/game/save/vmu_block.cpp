// Building a VMU file block from a descriptor in memory.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

// Descriptor of a file to be written to a memory card.
class BlockDescriptor : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t name() const { return at(0); }          // 16 characters
    uint32_t comment() const { return at(16); }      // 32 characters
    uint32_t icon_name() const { return at(48); }    // 16 characters
    uint16_t icon_kind() const { return load<uint16_t>(at(64)); }
    int16_t icon_frames() const { return load<int16_t>(at(66)); }
    uint16_t palette_kind() const { return load<uint16_t>(at(68)); }
    uint32_t crc_address() const { return at(70); }
    uint16_t crc() const { return load<uint16_t>(at(70)); }
    uint32_t data_bytes() const { return load<uint32_t>(at(72)); }
};

// Layout of the block built from a descriptor.
constexpr uint32_t kOutName = 0;
constexpr uint32_t kOutComment = 18;
constexpr uint32_t kOutIconName = 52;
// Pointers into the descriptor's trailing data, laid out one after another.
constexpr uint32_t kOutHeaderData = 68;    // descriptor + 96
constexpr uint32_t kOutIconData = 72;      // descriptor + 128
constexpr uint32_t kOutPaletteData = 80;   // after the icon data (0 without a palette)
constexpr uint32_t kOutPayload = 88;       // after the palette data (0 without a payload)
constexpr uint32_t kOutPayloadBytes = 92;
constexpr uint32_t kOutIconKind = 76;
constexpr uint32_t kOutIconFrames = 78;
constexpr uint32_t kOutPaletteKind = 84;

constexpr uint32_t kNameBytes = 16;
constexpr uint32_t kCommentBytes = 32;
constexpr uint32_t kIconNameBytes = 16;
constexpr uint32_t kHeaderDataOffset = 96;
constexpr uint32_t kPaletteBytes = 128;    // fixed part that precedes the pictures
constexpr uint32_t kMaxKind = 3;
constexpr uint32_t kMaxDataBytes = 0xE1000;
constexpr uint32_t kIconSizeTable = 0x0C18A588;    // words indexed by icon kind
constexpr uint32_t kPaletteSizeTable = 0x0C18A598; // words indexed by palette kind

constexpr int32_t kErrorBadDescriptor = -223;
constexpr int32_t kErrorBadCrc = -224;
constexpr uint32_t kCalcCrc = 0x0C023758;  // buCalcCRC(data, length)

void copy_field(uint32_t from, uint32_t to, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; ++i) {
        store<uint8_t>(to + i, load<uint8_t>(from + i));
    }
}

}  // namespace

// Fills `out` from the descriptor and verifies the descriptor's CRC. Returns 0, -223 for out-of-range
// kinds or sizes, or -224 when the CRC (computed with its own field cleared) differs from the stored one.
int32_t build_block(uint32_t out, uint32_t descriptor_address) {
    GuestFrame frame(24);  // five saved registers and the return address
    const BlockDescriptor source(descriptor_address);
    if (source.icon_kind() == 0 || source.icon_kind() > kMaxKind || source.palette_kind() > kMaxKind ||
        source.data_bytes() > kMaxDataBytes) {
        return kErrorBadDescriptor;
    }
    const uint32_t icon_bytes = load<uint32_t>(kIconSizeTable + source.icon_kind() * 4);
    const uint32_t palette_bytes = load<uint32_t>(kPaletteSizeTable + source.palette_kind() * 4);
    const uint32_t total = icon_bytes + palette_bytes + source.data_bytes() + kPaletteBytes;
    if (total > kMaxDataBytes) return kErrorBadDescriptor;

    copy_field(source.name(), out + kOutName, kNameBytes);
    store<uint8_t>(out + kOutName + kNameBytes, 0);
    copy_field(source.comment(), out + kOutComment, kCommentBytes);
    store<uint8_t>(out + kOutComment + kCommentBytes, 0);
    copy_field(source.icon_name(), out + kOutIconName, kIconNameBytes);
    store<uint8_t>(out + kOutIconName + kIconNameBytes, 0);

    store<int16_t>(out + kOutIconFrames, source.icon_frames());
    store<int16_t>(out + kOutIconKind, static_cast<int16_t>(source.icon_kind()));
    store<uint32_t>(out + kOutHeaderData, descriptor_address + kHeaderDataOffset);
    uint32_t cursor = descriptor_address + kPaletteBytes;
    store<uint32_t>(out + kOutIconData, cursor);
    cursor += icon_bytes;
    store<int16_t>(out + kOutPaletteKind, static_cast<int16_t>(source.palette_kind()));
    if (source.palette_kind() == 0) {
        store<uint32_t>(out + kOutPaletteData, 0);
    } else {
        store<uint32_t>(out + kOutPaletteData, cursor);
        cursor += palette_bytes;
    }
    store<uint32_t>(out + kOutPayloadBytes, source.data_bytes());
    if (source.data_bytes() == 0) {
        store<uint32_t>(out + kOutPayload, 0);
    } else {
        store<uint32_t>(out + kOutPayload, cursor);
    }

    // The CRC covers the whole descriptor and image with the CRC field itself cleared.
    const uint16_t stored_crc = source.crc();
    store<uint16_t>(source.crc_address(), 0);
    const uint32_t crc = call_game<uint32_t>(kCalcCrc, descriptor_address, total);
    store<uint16_t>(source.crc_address(), stored_crc);
    return static_cast<uint16_t>(crc) == stored_crc ? 0 : kErrorBadCrc;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C02360C, vmu_build_block_crc, game::save::build_block)
