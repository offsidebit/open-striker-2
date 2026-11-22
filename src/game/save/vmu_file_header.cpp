// Preparing a save file for the memory card: the description of its menu texts, icon and data, from which the
// file image is built and the card slot is set up to write it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kFillWords = 0x0C10CD8E;        // mem_fill_u32(destination, value, bytes)
constexpr uint32_t kCopyString = 0x0C02FCDC;       // vmu_header_copy_str(destination, source)
constexpr uint32_t kCopyWords = 0x0C10CDD0;        // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kMakeFileImage = 0x0C0233C0;    // vmu_make_backup_file_image(image, description) -> blocks
constexpr uint32_t kBlockCount = 0x0C0235B8;       // util_block_count(icons, eye-catch type, data bytes)
constexpr uint32_t kInitSlot = 0x0C023180;         // vmu_init_slot(port, name, image, blocks; header, flags)

constexpr uint32_t kFileImage = 0x0C349F48;        // where the file image is built
constexpr uint32_t kSlotFlags = 0x80000000;

// Per-file constant tables, indexed by the file kind.
constexpr uint32_t kMenuTexts = 0x0C1A2764, kMenuTextBytes = 15;
constexpr uint32_t kGameNames = 0x0C17FDD0, kGameNameBytes = 16;
constexpr uint32_t kPalettes = 0x0C1A1924, kPaletteShift = 5;          // 32 bytes each
constexpr uint32_t kIconBitmaps = 0x0C1A1964, kIconBitmapShift = 9;    // 512 bytes per icon
constexpr uint32_t kFirstIconByKind = 0x0C1A2782;                       // signed bytes
constexpr uint32_t kKindWithOneIcon = 1;
constexpr int16_t kOneIcon = 1, kThreeIcons = 3;
constexpr int16_t kAnimationSpeed = 6;

// The description vmu_make_backup_file_image reads (see backup_file_image.cpp).
constexpr uint32_t kDescriptionBytes = 96;
class FileDescription : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t menu_text() const { return at(0); }
    uint32_t file_text() const { return at(18); }
    uint32_t game_name() const { return at(52); }
    void set_palette(uint32_t value) const { store<uint32_t>(at(68), value); }
    void set_icons(uint32_t value) const { store<uint32_t>(at(72), value); }
    uint16_t icon_count() const { return load<uint16_t>(at(76)); }
    void set_icon_count(int16_t value) const { store<int16_t>(at(76), value); }
    void set_animation_speed(int16_t value) const { store<int16_t>(at(78), value); }
    void set_eyecatch(uint32_t value) const { store<uint32_t>(at(80), value); }
    uint16_t eyecatch_type() const { return load<uint16_t>(at(84)); }
    void set_eyecatch_type(int16_t value) const { store<int16_t>(at(84), value); }
    void set_data(uint32_t value) const { store<uint32_t>(at(88), value); }
    uint32_t data_size() const { return load<uint32_t>(at(92)); }
    void set_data_size(uint32_t value) const { store<uint32_t>(at(92), value); }
};

}  // namespace

// vmu_build_file_header: describes a save file of kind `kind` - its menu text, palette, game name and icons come
// from the kind's tables (the icons starting `icon_offset` icons into them; kind 1 has one icon, the others three),
// the file text is `file_text`, the data `data`/`data_bytes` - builds its image and sets up card port `port` to
// write it under `name` with `header`. Returns vmu_init_slot's result.
int32_t vmu_build_file_header(uint32_t port, uint32_t data, uint32_t kind, uint32_t data_bytes) {
    const uint32_t file_text = stack_argument(0);
    const uint32_t name = stack_argument(1);
    const uint32_t header = stack_argument(2);
    const uint32_t icon_offset = stack_argument<uint8_t>(3);

    GuestFrame frame(8 + 12 + kDescriptionBytes);  // saved register, return address, three spilled arguments
    store<uint32_t>(frame[0], port);
    store<uint32_t>(frame[4], data);
    store<uint32_t>(frame[8], data_bytes);
    const FileDescription description(frame[12]);
    call_game<void>(kFillWords, description.address(), 0u, kDescriptionBytes);

    call_game<uint32_t>(kCopyString, description.menu_text(), kMenuTexts + kind * kMenuTextBytes);
    call_game<uint32_t>(kCopyString, description.file_text(), file_text);
    call_game<uint32_t>(kCopyWords, description.game_name(), kGameNames + kind * kGameNameBytes, kGameNameBytes);
    description.set_palette(kPalettes + (kind << kPaletteShift));
    const uint32_t firstIcon = static_cast<uint32_t>(load<int8_t>(kFirstIconByKind + kind)) + icon_offset;
    description.set_icons(kIconBitmaps + (firstIcon << kIconBitmapShift));
    description.set_icon_count(kind == kKindWithOneIcon ? kOneIcon : kThreeIcons);
    description.set_animation_speed(kAnimationSpeed);
    description.set_eyecatch(0);
    description.set_eyecatch_type(0);
    description.set_data(load<uint32_t>(frame[4]));
    description.set_data_size(load<uint32_t>(frame[8]));

    call_game<int32_t>(kMakeFileImage, kFileImage, description.address());
    const uint32_t blocks = call_game<uint32_t>(kBlockCount, static_cast<uint32_t>(description.icon_count()),
                                                static_cast<uint32_t>(description.eyecatch_type()),
                                                description.data_size());
    const PushedWords pushed{kSlotFlags, header};
    return call_game<int32_t>(kInitSlot, load<uint32_t>(frame[0]), name, kFileImage, blocks);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1221C0, vmu_build_file_header, game::save::vmu_build_file_header)
