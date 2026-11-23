// A bit-exact signature of a render::Frame, for the renderer migration (docs/09).
//
// The pixel oracle can hide ordering and material changes: two frames can look
// identical in a screenshot while drawing different vertices in a different
// order. This hash covers everything the renderer consumes - the frame setup,
// each draw's material fields and each vertex - so a producer change is either
// provably neutral or provably not.
#pragma once
#include <cstdint>
#include <cstdio>

#include "frame.h"

namespace vs2::render {

// FNV-1a over the setup, then per draw the material fields and the vertices.
uint64_t hash_frame(const Frame& frame);

// Writes a readable form for diffing (VS2_FRAME_DUMP): one line per draw and
// one per vertex, floats as their bit patterns so the text is exact.
void dump_frame(const Frame& frame, std::FILE* out);

}  // namespace vs2::render
