// The tile accelerator's parameter stream decoded into a native frame (ta_decoder.cpp).
#pragma once
#include <cstdint>
#include <vector>

#include "frame.h"

namespace vs2 {

// Decodes one frame's TA parameter stream into `frame` (vertices, draws, shadow volumes; the setup is left alone).
void decode_ta(const std::vector<uint8_t>& stream, render::Frame& frame);

// The native material of a polygon header's ISP, TSP and texture control words.
render::Material material_from_pvr(uint32_t isp, uint32_t tsp, uint32_t tcw, bool shadowReceiver);

inline void unpack_argb(uint32_t c, uint8_t out[4]) {   // -> RGBA
    out[0] = (c >> 16) & 0xFF;
    out[1] = (c >> 8) & 0xFF;
    out[2] = c & 0xFF;
    out[3] = c >> 24;
}

}  // namespace vs2
