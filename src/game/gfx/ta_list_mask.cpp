// Choosing the tile accelerator list types in use (opaque, opaque modifier, translucent, translucent modifier,
// punch-through: bits 0..4 of 0C23AAC4) and the block size code of each, packed as ta_set_list_options unpacks it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kEnabledLists = 0x0C23AAC4;    // bit per list in use
constexpr uint32_t kSingleBuffer = 0x0C23A9A0;    // 1: single-buffer mode
constexpr uint32_t kDirectList = 0x0C23AA7C;      // in that mode: 32 + the list sent straight to the FIFO
constexpr uint32_t kFirstDirectList = 32;
constexpr uint32_t kListTypes = 5;
constexpr uint32_t kListOptions = 0x0C23A6C4;     // the packed option word last set
constexpr uint32_t kPassFlags = 0x0C23A660, kMultiPass = 0x20;
constexpr uint32_t kFourPasses = 0x0C23AAC0;

// Block size codes: 0 none, 1 eight words, 2 sixteen, 3 thirty-two.
constexpr uint32_t kCodeShifts[kListTypes] = {17, 19, 21, 23, 25};
constexpr uint32_t kCodeMask = 3;
constexpr uint32_t kDirectionBit = 0x10000;
constexpr uint32_t kSizeTableCopy = 0x0C12B4F0;   // four words the original copies to its frame and never reads

}  // namespace

// ta_build_list_mask: the five arguments (the fifth on the stack) are the block counts asked for each list type. In
// single-buffer mode the list sent straight to the FIFO gets one more; the fifth count is written back into its
// stack word. Sets the bit of every list type with a non-zero count in 0C23AAC4 and returns how many there are.
int32_t build_list_mask(uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent, uint32_t translucentModifier) {
    // The fifth argument's stack word, which the original updates in place.
    const uint32_t punchThroughSlot = g_cpu.r[15];
    GuestFrame frame(40);   // r10..r14 and a table of five words
    const uint32_t extra = frame[0];
    for (uint32_t list = 0; list < kListTypes; ++list) store<uint32_t>(extra + 4 * list, 0);
    if (load<uint32_t>(kSingleBuffer) == 1) {
        // Each candidate is tested against a fresh read of the mode word.
        for (uint32_t list = 0; list < kListTypes; ++list) {
            if (load<uint32_t>(kDirectList) == kFirstDirectList + list) store<uint32_t>(extra + 4 * list, 1);
        }
    }
    const uint32_t counts[kListTypes] = {opaque + load<uint32_t>(extra), opaqueModifier + load<uint32_t>(extra + 4),
                                         translucent + load<uint32_t>(extra + 8),
                                         translucentModifier + load<uint32_t>(extra + 12),
                                         load<uint32_t>(punchThroughSlot) + load<uint32_t>(extra + 16)};
    store<uint32_t>(punchThroughSlot, counts[4]);
    store<uint32_t>(kEnabledLists, 0);
    int32_t used = 0;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        if (counts[list] == 0) continue;
        store<uint32_t>(kEnabledLists, load<uint32_t>(kEnabledLists) | 1u << list);
        ++used;
    }
    return used;
}

// ta_pack_list_options: the block size codes for list types with the given demands (the punch-through one and a
// size mode on the stack). The opaque modifier and translucent modifier lists get code 1 when used, punch-through
// code 2. In size mode 1 the opaque and translucent lists get code 2; otherwise code 3, except that when both are
// used the one asking for fewer blocks (the translucent one on a tie) gets code 2. In single-buffer mode the list
// sent straight to the FIFO gets the largest code. Returns the low byte of the current option word with the codes
// and the list direction bit; when multi-pass, 0C23AAC0 (four passes) is set when the opaque modifier,
// translucent and punch-through lists all have a code.
uint32_t pack_list_options(uint32_t opaque, uint32_t opaqueModifier, uint32_t translucent,
                           uint32_t translucentModifier) {
    const uint32_t punchThrough = stack_argument(0);
    const uint32_t sizeMode = stack_argument(1);
    GuestFrame frame(40);   // r9..r14 and the four-word table copy
    for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(frame[4 * i], load<uint32_t>(kSizeTableCopy + 4 * i));
    const uint32_t current = load<uint32_t>(kListOptions) & 0xFF;
    constexpr uint32_t kOpaque = 0, kOpaqueModifier = 1, kTranslucent = 2, kTranslucentModifier = 3, kPunch = 4;
    constexpr uint32_t kEightWords = 1, kSixteenWords = 2, kThirtyTwoWords = 3;
    uint32_t code[kListTypes] = {};
    if (opaqueModifier != 0) code[kOpaqueModifier] = kEightWords;
    if (translucentModifier != 0) code[kTranslucentModifier] = kEightWords;
    if (punchThrough != 0) code[kPunch] = kSixteenWords;
    if (sizeMode == 1) {
        if (opaque != 0) code[kOpaque] = kSixteenWords;
        if (translucent != 0) code[kTranslucent] = kSixteenWords;
    } else {
        if (opaque != 0) code[kOpaque] = kThirtyTwoWords;
        if (translucent != 0) code[kTranslucent] = kThirtyTwoWords;
        if (opaque != 0 && translucent != 0) {
            if (opaque >= translucent)
                code[kTranslucent] = kSixteenWords;
            else
                code[kOpaque] = kSixteenWords;
        }
    }
    if (load<uint32_t>(kSingleBuffer) == 1) {
        // Each candidate is tested against a fresh read of the mode word.
        constexpr uint32_t kDirectCode[kListTypes] = {kThirtyTwoWords, kSixteenWords, kThirtyTwoWords, kSixteenWords,
                                                      kThirtyTwoWords};
        for (uint32_t list = 0; list < kListTypes; ++list) {
            if (load<uint32_t>(kDirectList) == kFirstDirectList + list) code[list] = kDirectCode[list];
        }
    }
    uint32_t packed = kDirectionBit;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        packed |= (code[list] << kCodeShifts[list]) & (kCodeMask << kCodeShifts[list]);
    }
    const uint32_t options = current | packed;
    if (load<uint32_t>(kPassFlags) & kMultiPass) {
        const bool fourPasses = code[kOpaqueModifier] != 0 && code[kTranslucent] != 0 && code[kPunch] != 0;
        store<uint32_t>(kFourPasses, fourPasses ? 1 : 0);
    }
    return options;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C050C36, ta_pack_list_options, game::gfx::pack_list_options)
VS2_GAME_FUNCTION(0x0C050AF0, ta_build_list_mask, game::gfx::build_list_mask)
