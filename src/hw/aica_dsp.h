// The AICA's effects processor: a 128-step microprogram run once per sample over the voices' effect sends.
#pragma once
#include <cstdint>

namespace vs2::dsp {

constexpr int kBlock = 64;   // the most samples one call of run_block takes

// The microprogram, coefficients, address offsets or ring buffer register changed: decode them again from the AICA
// register file before the next block.
void registers_changed();

// Runs the microprogram for `count` samples (at most kBlock). `sends[i]` are the 16 effect sends of sample i;
// `effects[e][i]` receives the output of effect e (16-bit range, before its level and pan).
void run_block(const uint8_t* registers, uint8_t* soundRam, const int32_t (*sends)[16], int count,
               int32_t (*effects)[kBlock]);

}  // namespace vs2::dsp
