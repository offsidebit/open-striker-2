#pragma once
#include <cstdint>

namespace vs2 {

// The consumer of the parameter stream: the frontend decodes each block into a native frame as it arrives
// (src/platform/ta_decoder.cpp); the headless build ignores it. A context is keyed by the parameter memory it
// stands for (ta_context_key of TA_ISP_BASE when lists start, of PARAM_BASE when it is rendered).
void ta_stream_open(uint32_t key);
void ta_stream_block(uint32_t key, const uint8_t* block);
inline uint32_t ta_context_key(uint32_t base) { return base & 0xF00000; }

void ta_list_init(uint32_t ispBase, uint32_t olBase);
void ta_list_cont();
uint32_t ta_next_opb();
uint32_t holly_sb(uint32_t a);
uint32_t pvr_reg(uint32_t a);
uint32_t* pvr_regs();

}  // namespace vs2
