// Validation of a VMU slot header and the slot name buffers.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kModeSizeCheckOffset = 8;        // mode block word: zero enables the size checks below

// Slot object.
constexpr uint32_t kObjectHeaderOffset = 28;        // word: address of the header
constexpr uint32_t kObjectKindOffset = 4;           // word: set to 0..3 by the check
constexpr uint32_t kObjectWidthOffset = 16;         // halfword
constexpr uint32_t kObjectHeightOffset = 18;        // halfword

// Header fields (word offsets).
constexpr uint32_t kHeaderSize = 0;                 // one of 255/511/1023/2047; every other field is bounded by it
constexpr uint32_t kHeaderSizeCopy = 8;             // must equal kHeaderSize
constexpr uint32_t kHeaderFieldA = 12;              // 0 <= value < size
constexpr uint32_t kHeaderWidth = 16;
constexpr uint32_t kHeaderFieldB = 20;              // 0 <= value < size
constexpr uint32_t kHeaderHeight = 24;
constexpr uint32_t kHeaderFieldC = 52;              // 0 <= value <= size
constexpr uint32_t kHeaderFieldD = 56;              // 0 <= value <= size

constexpr int32_t kMaxSize = 2047;
constexpr int32_t kInvalid = -1;

// Slot name buffers: 13 bytes each in the 128-byte slot records of 0x0C1B2550.
constexpr uint32_t kSlotRecords = 0x0C1B2550;
constexpr uint32_t kNameAOffset = 44;
constexpr uint32_t kNameBOffset = 60;
constexpr int kNameBufferBytes = 13;
constexpr int kNameMaxChars = 12;

}  // namespace

// Checks the header of a slot object (word at +28); on success records the
// size class (255 -> 0, 511 -> 1, 1023 -> 2, 2047 -> 3) at object +4 and
// returns 0, otherwise -1.
int check_slot_valid(uint32_t object) {
    const uint32_t header = load<uint32_t>(object + kObjectHeaderOffset);
    const int32_t size = load<int32_t>(header + kHeaderSize);
    if (size < 1 || size > kMaxSize) return kInvalid;
    if (size != load<int32_t>(header + kHeaderSizeCopy)) return kInvalid;
    const int32_t field_a = load<int32_t>(header + kHeaderFieldA);
    if (field_a < 0 || field_a >= size) return kInvalid;
    const int32_t field_b = load<int32_t>(header + kHeaderFieldB);
    if (field_b < 0 || field_b >= size) return kInvalid;
    const int32_t field_c = load<int32_t>(header + kHeaderFieldC);
    if (field_c < 0 || field_c > size) return kInvalid;
    const int32_t field_d = load<int32_t>(header + kHeaderFieldD);
    if (field_d < 0 || field_d > size) return kInvalid;
    if (load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kModeSizeCheckOffset) == 0) {
        if (load<int16_t>(object + kObjectWidthOffset) < load<int32_t>(header + kHeaderWidth)) return kInvalid;
        if (load<int16_t>(object + kObjectHeightOffset) < load<int32_t>(header + kHeaderHeight)) return kInvalid;
    }
    uint32_t kind;
    switch (load<int32_t>(header + kHeaderSize)) {
        case 255: kind = 0; break;
        case 511: kind = 1; break;
        case 1023: kind = 2; break;
        case 2047: kind = 3; break;
        default: return kInvalid;
    }
    store<uint32_t>(object + kObjectKindOffset, kind);
    return 0;
}

// Replaces the two names of slot `index`: both 13-byte buffers are cleared,
// then up to 12 characters (stopping at NUL) of each given string are copied in.
void set_slot_names(uint32_t index, uint32_t name_a, uint32_t name_b) {
    const uint32_t record = kSlotRecords + (index << 7);
    for (int i = 0; i < kNameBufferBytes; ++i) store<uint8_t>(record + kNameAOffset + static_cast<uint32_t>(i), 0);
    for (int i = 0; i < kNameBufferBytes; ++i) store<uint8_t>(record + kNameBOffset + static_cast<uint32_t>(i), 0);
    uint32_t destination = record + kNameAOffset;
    for (int i = 0; i < kNameMaxChars && load<int8_t>(name_a) != 0; ++i) {
        store<uint8_t>(destination++, load<uint8_t>(name_a++));
    }
    destination = record + kNameBOffset;
    for (int i = 0; i < kNameMaxChars && load<int8_t>(name_b) != 0; ++i) {
        store<uint8_t>(destination++, load<uint8_t>(name_b++));
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C03659C, vmu_check_slot_valid, game::save::check_slot_valid)
VS2_GAME_FUNCTION(0x0C032CAC, vmu_set_slot_name, game::save::set_slot_names)
