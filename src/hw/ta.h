#pragma once
#include <cstdint>
#include <vector>

namespace vs2 {

// One frame's worth of TA parameter data, keyed by the ISP/param base it was
// written to (so STARTRENDER can find the list it should draw).
struct TaContext {
    uint32_t key = 0;
    std::vector<uint8_t> data;   // raw 32-byte TA parameter blocks, in order
};

void ta_list_init(uint32_t ispBase, uint32_t olBase);
void ta_list_cont();
uint32_t ta_next_opb();
TaContext* ta_find_context(uint32_t paramBase);
uint32_t holly_sb(uint32_t a);
uint32_t pvr_reg(uint32_t a);
uint32_t* pvr_regs();

}  // namespace vs2
