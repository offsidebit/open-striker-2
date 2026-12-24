// The caches' shutdown at syHwFinish: the library turns both caches off, invalidates every operand-cache line
// through the address array and invalidates the instruction cache, running the routine from the uncached P2
// mirror of its own code (the caches are switched off underneath it).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// Disables both caches (CCR 0), writes 0 to every operand-cache address-array entry (invalidating each line
// without writing it back), invalidates the instruction cache (CCR.ICI) and leaves CCR at 0.
void cpu_disable_caches() {
    constexpr uint32_t kCacheControl = 0xFF00001C;   // CCR
    constexpr uint32_t kOperandArray = 0xF4000000, kOperandArrayEnd = 0xF4004000;
    constexpr uint32_t kLineBytes = 32;
    constexpr uint32_t kInvalidateInstructions = 0x800;   // CCR.ICI
    constexpr uint32_t kLoopHead = 0x0C0499E0;
    bus::store<uint32_t>(kCacheControl, 0);
    uint32_t entry = kOperandArray;
    for (;;) {
        bus::store<uint32_t>(entry, 0);
        entry += kLineBytes;
        if (static_cast<int32_t>(entry) >= static_cast<int32_t>(kOperandArrayEnd)) break;
        loop_back_edge(kLoopHead);
    }
    bus::store<uint32_t>(kCacheControl, kInvalidateInstructions);
    bus::store<uint32_t>(kCacheControl, 0);
}

// Continues into cpu_disable_caches through its P2 (uncached) mirror. The original keeps the target address in a
// stack word for the jump; it is left below the stack pointer as there.
void cpu_disable_caches_uncached() {
    constexpr uint32_t kUncached = 0xA0000000;
    constexpr uint32_t kDisableCaches = 0x0C0499D6;
    const uint32_t target = kDisableCaches | kUncached;
    bus::store<uint32_t>(g_cpu.r[15] - 4, target);
    tail_call_game(target);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0499C6, sdk_or_flags_jump, game::engine::cpu_disable_caches_uncached)
VS2_GAME_FUNCTION(0x0C0499D6, sdk_zero_table_entries, game::engine::cpu_disable_caches)
