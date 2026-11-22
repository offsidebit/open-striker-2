// Setting the tile accelerator's list options: the packed option word is unpacked into the list direction and the
// five list types' block size codes, and the two parities' TA buffers (32 bytes each at 0C23AAC8) are laid out:
// the region array at the top, below it the object pointer lists, the ISP parameters from the bottom.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kListOptions = 0x0C23A6C4;    // the packed option word as given
constexpr uint32_t kDirection = 0x0C23AB08;      // bit 16 of the options
constexpr uint32_t kBlockSizeCodes = 0x0C23AB0C; // five words: two bits each from bits 17, 19, 21, 23 and 25
constexpr uint32_t kDirectionBit = 0x10000, kDirectionShift = 16;
constexpr uint32_t kFirstCodeShift = 17, kCodeMask = 3, kListTypes = 5;
constexpr uint32_t kSecondaryFlag = 1;           // bit 0: picks the order argument of the dummy object build

constexpr uint32_t kBufferBytes = 0x0C23AAB4;    // bytes of each parity's TA buffer
constexpr uint32_t kParameterBytes = 0x0C23AAA8; // three quarters of a buffer: the ISP parameter area
constexpr uint32_t kTilesX = 0x0C23AAB8, kTilesY = 0x0C23AABC;
constexpr uint32_t kPassFlags = 0x0C23A660, kMultiPass = 0x20, kLeadingDummy = 0x80;
constexpr uint32_t kFourPasses = 0x0C23AAC0;

// Per-parity TA buffer (0C23AAC8 + 32 * parity; TaBuffers in gfx/records.h starts at its +4).
constexpr uint32_t kParities = 2, kParityBytes = 32;
constexpr uint32_t kBuffers = 0x0C23AAC8;
constexpr uint32_t kStart = 0, kRegionBase = 4, kListBase = 12, kListLimit = 16, kNextBlockInit = 20;
constexpr uint32_t kIspBase = 24, kIspLimit = 28;

// Region array bytes per tile: one pass, two, or four (with 0C23AAC0) when multi-pass; and the leading dummy entry.
constexpr uint32_t kRegionEntryBytes = 24, kQuadPassHeader = 68, kLeadingDummyBytes = 24;
constexpr uint32_t kListAlignment = 32, kObjectAlignment = 128, kIspLimitMargin = 256;

constexpr uint32_t kObjectBufferBytes = 0x0C058D40;   // ta_object_buffer_bytes(tiles)
constexpr uint32_t kBuildRegionArray = 0x0C058F60;    // ta_build_region_array(width, height, 0, 1, [parity, order])

uint32_t buffer_field(uint32_t parity, uint32_t field) { return kBuffers + kParityBytes * parity + field; }
uint32_t get(uint32_t parity, uint32_t field) { return load<uint32_t>(buffer_field(parity, field)); }
void set(uint32_t parity, uint32_t field, uint32_t value) { store<uint32_t>(buffer_field(parity, field), value); }

uint32_t align_down(uint32_t value, uint32_t alignment) { return value & ~(alignment - 1); }

void lay_out_buffer(uint32_t parity, uint32_t objectBytes) {
    set(parity, kRegionBase, get(parity, kStart) + load<uint32_t>(kBufferBytes));
    // The region array, sized for the tile count, ends at the top of the buffer.
    if (load<uint32_t>(kPassFlags) & kMultiPass) {
        if (load<uint32_t>(kFourPasses) != 0) {
            set(parity, kRegionBase, get(parity, kRegionBase) - kQuadPassHeader);
            const uint32_t tiles = multiply_32(load<uint32_t>(kTilesY), load<uint32_t>(kTilesX));
            set(parity, kRegionBase, get(parity, kRegionBase) - 4 * kRegionEntryBytes * tiles);
        } else {
            const uint32_t tiles = multiply_32(load<uint32_t>(kTilesY), load<uint32_t>(kTilesX));
            set(parity, kRegionBase, get(parity, kRegionBase) - 2 * kRegionEntryBytes * tiles);
        }
    } else {
        const uint32_t tiles = multiply_32(load<uint32_t>(kTilesY), load<uint32_t>(kTilesX));
        set(parity, kRegionBase, get(parity, kRegionBase) - kRegionEntryBytes * tiles);
    }
    if (load<uint32_t>(kPassFlags) & kLeadingDummy) {
        set(parity, kRegionBase, get(parity, kRegionBase) - kLeadingDummyBytes);
    }

    // The object lists sit right below the region array; which bound is the base depends on the list direction.
    const uint32_t parameterEnd = align_down(get(parity, kStart) + load<uint32_t>(kParameterBytes), kListAlignment);
    if (load<uint32_t>(kDirection) == 0) {
        set(parity, kListBase, parameterEnd);
        set(parity, kListLimit, align_down(get(parity, kRegionBase) - objectBytes, kObjectAlignment));
        set(parity, kNextBlockInit, get(parity, kListBase) + objectBytes);
    } else {
        set(parity, kListBase, align_down(get(parity, kRegionBase) - objectBytes, kObjectAlignment));
        set(parity, kListLimit, parameterEnd);
        set(parity, kNextBlockInit, get(parity, kListBase));
    }
    set(parity, kIspBase, get(parity, kStart));
    set(parity, kIspLimit, get(parity, kStart) + load<uint32_t>(kParameterBytes) - kIspLimitMargin);
}

}  // namespace

// ta_set_list_options: takes the packed option word on the stack (see the top of the file), stores it, unpacks it,
// lays out both parities' buffers (the ISP parameter area is three quarters of a buffer) and builds the
// translucent dummy object's region array for both parities, the first one's words staying pushed during the
// second build as in the original.
void set_list_options() {
    const uint32_t options = stack_argument(0);
    GuestFrame frame(32);   // r8..r14 and pr
    store<uint32_t>(kListOptions, options);
    const uint32_t order = (options & kSecondaryFlag) == 0 ? 1 : 0;
    store<uint32_t>(kDirection, (options & kDirectionBit) >> kDirectionShift);
    for (uint32_t list = 0; list < kListTypes; ++list) {
        store<uint32_t>(kBlockSizeCodes + 4 * list, (options >> (kFirstCodeShift + 2 * list)) & kCodeMask);
    }
    store<uint32_t>(kParameterBytes, 3 * (load<uint32_t>(kBufferBytes) >> 2));
    const uint32_t tiles = multiply_32(load<uint32_t>(kTilesY), load<uint32_t>(kTilesX));
    const uint32_t objectBytes = call_game<uint32_t>(kObjectBufferBytes, tiles);
    for (uint32_t parity = 0; parity < kParities; ++parity) lay_out_buffer(parity, objectBytes);

    PushedWords firstParity{order, 0};
    call_game(kBuildRegionArray, load<uint32_t>(kTilesX), load<uint32_t>(kTilesY), 0, 1);
    PushedWords secondParity{order, 1};
    call_game(kBuildRegionArray, load<uint32_t>(kTilesX), load<uint32_t>(kTilesY), 0, 1);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C059686, ta_set_list_options, game::gfx::set_list_options)
