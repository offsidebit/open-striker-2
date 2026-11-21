// Operand-cache maintenance.
#include "abi.h"

namespace vs2::game::engine {

// mem_cache_invalidate(address, blocks): `ocbi` on `blocks` consecutive 32-byte cache lines from `address`, so that
// data a DMA wrote to memory is read afresh. The port's memory has no operand cache in front of it (the CPU model
// executes ocbi as nothing), so the loop has no effect to reproduce.
void invalidate_cache_blocks(uint32_t /*address*/, uint32_t /*blocks*/) {}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02264A, mem_cache_invalidate, game::engine::invalidate_cache_blocks)
