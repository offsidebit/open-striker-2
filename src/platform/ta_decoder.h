// The tile accelerator's parameter stream decoded into native frames as it arrives (ta_decoder.cpp); the TA
// side (src/hw/ta.cpp) feeds it through ta_stream_open / ta_stream_block (ta.h).
#pragma once
#include <cstdint>
#include <vector>

#include "frame.h"

namespace vs2 {

// The frame built so far from the parameters sent to the TA context `key` (nullptr if none was opened), with its
// open strip finished. Its setup is left to the caller.
render::Frame* ta_stream_frame(uint32_t key);

// The native material of a polygon header's ISP, TSP and texture control words.
render::Material material_from_pvr(uint32_t isp, uint32_t tsp, uint32_t tcw, bool shadowReceiver);

inline void unpack_argb(uint32_t c, uint8_t out[4]) {   // -> RGBA
    out[0] = (c >> 16) & 0xFF;
    out[1] = (c >> 8) & 0xFF;
    out[2] = c & 0xFF;
    out[3] = c >> 24;
}

}  // namespace vs2
