// Start-up of the controller ports and the saved-configuration defaults.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kGetPortState = 0x0C1233B4;     // (port) -> address of the port's state word
constexpr uint32_t kApplyMasks = 0x0C11553C;       // (port, 4, 1024, a, b on the stack)
constexpr uint32_t kInitSlotEntry = 0x0C110E3C;    // (port) writes the default assignment of a port
constexpr uint32_t kReadLanguage = 0x0C023DD4;     // (output word)
constexpr uint32_t kReleaseGroupEntry = 0x0C0EC5A4;// (group, entry)
constexpr uint32_t kLoadLanguagePack = 0x0C0ED594;
constexpr uint32_t kAfterDevices = 0x0C112874;

constexpr uint32_t kSaveBase = 0x0C2DB4B4;
constexpr uint32_t kSaveSettings = 0x0C2DB4A0;     // three words cleared
constexpr uint32_t kSelectedLanguage = 0x0C349F2A; // byte: index into the pack table
constexpr uint32_t kPackTable = 0x0C1A08F4;        // words indexed by the language byte
constexpr uint32_t kFlagA = 0x0C1A08A8;            // bytes cleared before the language pack load
constexpr uint32_t kFlagB = 0x0C1A08A9;

constexpr uint32_t kDefaultState = 2047;           // port state word value that selects the first layout
constexpr uint32_t kMaskArg1 = 4;
constexpr uint32_t kMaskArg2 = 1024;
constexpr uint32_t kMaskArgLayoutA = 512;          // third argument and stack word, depending on the layout
constexpr uint32_t kMaskArgLayoutB = 2;
constexpr uint32_t kMaskStackLayoutA = 256;
constexpr uint32_t kMaskStackLayoutB = 512;

constexpr uint32_t kLayoutBase = 21;               // six 4-byte entries from this offset of the save block
constexpr uint32_t kLayoutEntries = 6;
constexpr uint32_t kLayoutEntryBytes = 4;
constexpr uint8_t kLayoutFlagByte = 32;
constexpr uint8_t kLayoutExtraBits = 7;
constexpr uint8_t kLayoutValueDefault = 1;
constexpr uint8_t kLayoutValueSpecial = 5;
constexpr uint32_t kLayoutSpecialIndex = 4;
constexpr uint8_t kLayoutFourth = 4;
constexpr uint8_t kStickDefault = 127;

constexpr uint32_t kGroupLanguage = 46;

// The saved configuration block at the start of the statistics block (kSaveBase).
class SavedConfig : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint8_t language_byte() const { return load<uint8_t>(at(0)); }
    void set_language_byte(uint8_t v) const { store<uint8_t>(at(0), v); }
    uint8_t flags() const { return load<uint8_t>(at(1)); }
    void set_flags(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_byte_18(uint8_t v) const { store<uint8_t>(at(18), v); }
    void set_byte_19(uint8_t v) const { store<uint8_t>(at(19), v); }
    void set_byte_20(uint8_t v) const { store<uint8_t>(at(20), v); }
    void set_word_48(uint32_t v) const { store<uint32_t>(at(48), v); }
    void set_half_52(uint16_t v) const { store<uint16_t>(at(52), v); }
    void set_stick_default(uint32_t offset, uint8_t v) const { store<uint8_t>(at(offset), v); }  // +45..+47
    uint32_t layout_entry_address(uint32_t index) const { return at(kLayoutBase + index * kLayoutEntryBytes); }
};

// One 4-byte layout entry of the saved configuration: flag byte, then three value bytes.
class LayoutEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint8_t flag_byte() const { return load<uint8_t>(at(0)); }
    void set_flag_byte(uint8_t v) const { store<uint8_t>(at(0), v); }
    void set_byte_1(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_byte_2(uint8_t v) const { store<uint8_t>(at(2), v); }
    void set_byte_3(uint8_t v) const { store<uint8_t>(at(3), v); }
};

// The mapping from the stored language value to the save block's first byte (value 5 and unknown values leave
// the byte as it was).
void store_language_byte(uint32_t language) {
    const SavedConfig config(kSaveBase);
    switch (language) {
        case 0: config.set_language_byte(0); break;
        case 1: config.set_language_byte(1); break;
        case 2: config.set_language_byte(3); break;
        case 3: config.set_language_byte(2); break;
        case 4: config.set_language_byte(4); break;
        default: break;
    }
}

// Reports the controller layout of port `port` to the mask handler (one stack argument).
void apply_masks(uint32_t port, bool default_layout) {
    GuestFrame argument(4);
    store<uint32_t>(argument[0], default_layout ? kMaskStackLayoutA : kMaskStackLayoutB);
    call_game<void>(kApplyMasks, port, kMaskArg1, kMaskArg2, default_layout ? kMaskArgLayoutA : kMaskArgLayoutB);
}

}  // namespace

// Initialises the pad layout for both ports from the first port's state, writes the default save-block
// assignments, chooses the first save byte from the stored language, then releases the language group entry
// and loads the language pack, then runs the closing step.
void init_devices() {
    GuestFrame frame(28);  // five saved registers, the return address and the local word
    const uint32_t first_state = call_game<uint32_t>(kGetPortState, 0u);
    call_game<uint32_t>(kGetPortState, 1u);
    apply_masks(0, load<uint32_t>(first_state) == kDefaultState);
    apply_masks(1, load<uint32_t>(first_state) == kDefaultState);

    const SavedConfig config(kSaveBase);
    config.set_language_byte(1);
    config.set_flags(config.flags() | 1);
    call_game<uint32_t>(kInitSlotEntry, 0u);
    call_game<uint32_t>(kInitSlotEntry, 1u);
    config.set_byte_19(1);
    config.set_byte_18(2);
    config.set_word_48(0);
    config.set_half_52(0);
    for (uint32_t i = 0; i < kLayoutEntries; ++i) {
        const LayoutEntry entry(config.layout_entry_address(i));
        entry.set_byte_1(0);
        entry.set_byte_2(i == kLayoutSpecialIndex ? kLayoutValueSpecial : kLayoutValueDefault);
        entry.set_byte_3(kLayoutFourth);
        entry.set_flag_byte(kLayoutFlagByte);
        if (i != 0 && i != kLayoutSpecialIndex) entry.set_flag_byte(entry.flag_byte() | kLayoutExtraBits);
    }
    config.set_byte_20(kLayoutFourth);
    for (const uint32_t offset : {45u, 46u, 47u}) config.set_stick_default(offset, kStickDefault);
    for (const uint32_t offset : {4u, 8u, 12u}) store<uint32_t>(kSaveSettings + offset, 0);

    call_game<uint32_t>(kReadLanguage, frame[0]);
    store_language_byte(load<uint32_t>(frame[0]));

    store<uint8_t>(kFlagA, 0);
    store<uint8_t>(kFlagB, 0);
    const uint32_t pack = load<uint32_t>(kPackTable + 4 * load<uint8_t>(kSelectedLanguage));
    call_game<uint32_t>(kReleaseGroupEntry, kGroupLanguage, pack);
    call_game<uint32_t>(kLoadLanguagePack);
    call_game<uint32_t>(kAfterDevices);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10DA58, game_init_devices, game::engine::init_devices)
