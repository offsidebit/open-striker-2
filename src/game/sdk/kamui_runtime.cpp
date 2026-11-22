// Kamui (libninja) run-time services: switching the rendering latency model, the trampoline the library's exception
// handlers use to run a user callback, and the installation of its PowerVR interrupt handler.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "registers.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kUncached = 0xA0000000;   // P2 alias of a physical address
constexpr uint32_t kAllMasked = 15;

}  // namespace

// kmChangeLatencyModel: lets a TA list still being filled finish (while 0C23A868 is set, the idle hook at 0C23A8C4
// runs with its argument 0C23A8C8, for at most 11 V-blanks of the counter 0C23A9CC), then switches the frame
// pipeline: `singleBuffer` goes to 0C23A9A0, `latency` to 0C23AA7C (bit 5: one list goes straight to the TA) and its
// low four bits - that list's number - to 0C23AA80. The frame slots are reset: slot 0 free, slots 1-3 unused, the
// filling, render and current slot 0. Returns 0.
int32_t km_change_latency_model(uint32_t singleBuffer, uint32_t latency) {
    constexpr uint32_t kVblankCount = 0x0C23A9CC, kWaitVblanks = 10;
    constexpr uint32_t kListEndPending = 0x0C23A868;
    constexpr uint32_t kIdleHook = 0x0C23A8C4, kIdleHookArgument = 0x0C23A8C8;
    constexpr uint32_t kSingleBuffer = 0x0C23A9A0, kDirectMode = 0x0C23AA7C, kDirectList = 0x0C23AA80;
    constexpr uint32_t kDirectListBits = 0xF;
    constexpr uint32_t kSlotStates = 0x0C23A9A8, kSlotCount = 4, kSlotFree = 0;
    constexpr int32_t kSlotUnused = -1;
    constexpr uint32_t kFillingSlot = 0x0C23A9B8, kRenderSlot = 0x0C23A9BC, kCurrentSlot = 0x0C23A9C0;
    constexpr uint32_t kFrameBytes = 20;   // r13, r14, pr and the two arguments
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(kVblankCount, 0);
    if (load<uint32_t>(kListEndPending) != 0) {
        for (;;) {
            const uint32_t hook = load<uint32_t>(kIdleHook);
            call_game(hook, load<uint32_t>(kIdleHookArgument));
            if (load<uint32_t>(kVblankCount) > kWaitVblanks) break;
            if (load<uint32_t>(kListEndPending) == 0) break;
            loop_back_edge(0x0C05041C);
        }
    }
    store<uint32_t>(kSingleBuffer, singleBuffer);
    store<uint32_t>(kDirectMode, latency);
    store<uint32_t>(kDirectList, latency & kDirectListBits);
    store<uint32_t>(kSlotStates, kSlotFree);
    for (uint32_t slot = 1; slot < kSlotCount; ++slot) store<int32_t>(kSlotStates + 4 * slot, kSlotUnused);
    store<uint32_t>(kFillingSlot, 0);
    store<uint32_t>(kRenderSlot, 0);
    store<uint32_t>(kCurrentSlot, 0);
    return 0;
}

// kmiExCallBackFunc: runs `callback(argument)` from an exception handler without disturbing the interrupted code's
// FPU state: FPSCR and fr0-fr15 are pushed on the stack (FPSCR.SZ cleared first, so as single words), and popped
// again afterwards. Like the original, the pops use the transfer size the callback left in FPSCR.SZ (register pairs
// when it is set) and the stack pointer the callback returned with.
void kmi_ex_callback_func(uint32_t callback, uint32_t argument) {
    constexpr uint32_t kFloatRegisters = 16;
    Sh4Ctx& cpu = g_cpu;
    uint32_t sp = cpu.r[15];
    const auto push = [&sp](uint32_t word) {
        sp -= 4;
        store<uint32_t>(sp, word);
    };
    const auto pop = [&sp] {
        const uint32_t word = load<uint32_t>(sp);
        sp += 4;
        return word;
    };
    const uint32_t savedFpscr = cpu.fpscr;
    push(savedFpscr);
    set_fpscr(&cpu, savedFpscr & ~FPSCR_SZ);
    for (uint32_t i = 0; i < kFloatRegisters; ++i) push(cpu.fr.u[i]);
    push(cpu.pr);
    cpu.r[15] = sp;
    call_game(callback, argument);
    sp = cpu.r[15];
    cpu.pr = pop();
    const bool pairs = (cpu.fpscr & FPSCR_SZ) != 0;
    for (uint32_t i = kFloatRegisters; i-- > 0;) {
        if (pairs) {
            uint32_t* const pair = dpair(&cpu, static_cast<int>(i));
            pair[0] = pop();
            pair[1] = pop();
        } else {
            cpu.fr.u[i] = pop();
        }
    }
    set_fpscr(&cpu, pop());
    cpu.r[15] = sp;
}

// kmiRegisterPhIntHandler: installs `handler` for the Holly level-6 interrupt (exception code 0x320, the slot at
// VBR + 0x224 of the vector table) with all interrupts masked, and routes the PowerVR's sources to that level: both
// level-6 masks cleared, every pending normal and error status bit acknowledged, then SB_IML6NRM = 0x002807EC
// (render done, V-blank in, H-blank in, YUV transfer end, the four list-transfer ends, channel-2 DMA end and the
// punch-through list end) and SB_IML6ERR = 0xE (strip-buffer hazard, ISP/TSP parameter and object-list pointer
// overflow). The caller's interrupt level is restored.
void kmi_register_ph_int_handler(uint32_t handler) {
    constexpr uint32_t kHandlerSlot = 0x224;
    constexpr uint32_t kIml6Normal = kUncached | reg::kSbIml6Nrm, kIml6Error = kUncached | reg::kSbIml6Err;
    constexpr uint32_t kStatusNormal = kUncached | reg::kSbIstNrm, kStatusError = kUncached | reg::kSbIstErr;
    constexpr uint32_t kAcknowledgeAll = 0xFFFFFFFF;
    constexpr uint32_t kPvrNormalSources = 0x002807EC, kPvrErrorSources = 0xE;
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kAllMasked);
    store<uint32_t>(g_cpu.vbr + kHandlerSlot, handler);
    store<uint32_t>(kIml6Normal, 0);
    store<uint32_t>(kIml6Error, 0);
    store<uint32_t>(kStatusNormal, kAcknowledgeAll);
    store<uint32_t>(kStatusError, kAcknowledgeAll);
    store<uint32_t>(kIml6Normal, kPvrNormalSources);
    store<uint32_t>(kIml6Error, kPvrErrorSources);
    set_interrupt_mask(savedLevel);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C050400, kmChangeLatencyModel, game::sdk::km_change_latency_model)
VS2_GAME_FUNCTION(0x0C058A54, kmiExCallBackFunc, game::sdk::kmi_ex_callback_func)
VS2_GAME_FUNCTION(0x0C058CC0, kmiRegisterPhIntHandler, game::sdk::kmi_register_ph_int_handler)
