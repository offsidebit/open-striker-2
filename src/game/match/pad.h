// The per-side pad mapping of the match controller.
//
// The controller keeps, from +0x5C, one pointer per side to a record whose
// first word is that side's pad number, and at +0x44 the buttons pressed this
// frame (+0x3C: held). The table at 0C192ECC holds one 44-byte button mapping
// per pad; its first word is the mask of the buttons that act as "confirm".
#pragma once
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::match {

constexpr uint32_t kSidePadRecords = 0x5C;    // controller: per side, pointer to the pad record
constexpr uint32_t kPressedButtons = 0x44;    // controller: u32 button mask, pressed this frame
constexpr uint32_t kHeldButtons = 0x3C;       // controller: u32 button mask, held
constexpr uint32_t kPadMappings = 0x0C192ECC;
constexpr uint32_t kPadMappingSize = 44;

// The button bits of `pads` (bit 0: first pad, bit 1: second pad), at a
// button's bit position in the first pad's half of the masks; the second pad's
// buttons sit 16 bits higher.
inline uint32_t pad_buttons(uint32_t pads, uint32_t bit) { return ((pads & 1) << bit) | ((pads & 2) << (bit + 15)); }

// The confirm mask of `side`'s pad. The original indexes the table with
// mul.l, leaving the byte offset in MACL; so does this.
inline uint32_t side_confirm_mask(ContextPointer context, uint32_t side) {
    const uint32_t pad = load<uint32_t>(load<uint32_t>(context.address + kSidePadRecords + 4 * side));
    const uint32_t offset = pad * kPadMappingSize;
    g_cpu.macl = offset;
    return load<uint32_t>(kPadMappings + offset);
}

// Whether `side` pressed one of its confirm buttons this frame.
inline bool side_pressed_confirm(ContextPointer context, uint32_t side) {
    const uint32_t mask = side_confirm_mask(context, side);
    return (load<uint32_t>(context.address + kPressedButtons) & mask) != 0;
}

}  // namespace vs2::game::match
