// Set-up of the game's interrupt dispatch: the Holly level-2 interrupt (exception code 0x3A0) and its event table,
// whose rows enable sources in the SB_IML2 mask registers and hang handlers on the callback lists.
//
// Both routines raise SR.IMASK to 14 while they work, reading and writing SR at the same points as the originals,
// so the interrupt window opens and closes exactly as there.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "registers.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kSetupLevel = 14;
constexpr uint32_t kUncached = 0xA0000000;   // P2 alias of a physical address

}  // namespace

// irq_vsync_init: at interrupt level 14, rebuilds the callback lists (util_cb_table_init), installs the level-2
// interrupt handler 0C022184 for exception code 0x3A0 (the handler it replaces is kept at 0C1AB68C), registers the
// per-frame routine sys_run_frame_callback_timed as the graphics library's V-sync callback - reporting a failure
// with trapa #0x31 - and clears the user frame hook. The caller's interrupt level is restored afterwards.
void irq_vsync_init() {
    constexpr uint32_t kCallbackTableInit = 0x0C021FD0;   // util_cb_table_init()
    constexpr uint32_t kVectorSwap = 0x0C022730;          // irq_vector_swap(code, handler) -> previous handler
    constexpr uint32_t kSetVSyncCallback = 0x0C049D1A;    // kmSetVSyncCallback(routine, argument) -> 0 on success
    constexpr uint32_t kHollyLevel2Code = 0x3A0, kLevel2Handler = 0x0C022184;
    constexpr uint32_t kPreviousLevel2Handler = 0x0C1AB68C;
    constexpr uint32_t kFrameRoutine = 0x0C022140;        // sys_run_frame_callback_timed
    constexpr uint32_t kFrameHook = 0x0C1AB680;           // optional user routine the frame routine runs
    constexpr uint32_t kTrapVSyncFailed = 0x31, kTrapVSyncFailedAt = 0x0C0222AE;
    constexpr uint32_t kFrameBytes = 8;                   // pr and the saved level
    GuestFrame frame(kFrameBytes);
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kSetupLevel);
    call_game(kCallbackTableInit);
    store<uint32_t>(kPreviousLevel2Handler, call_game<uint32_t>(kVectorSwap, kHollyLevel2Code, kLevel2Handler));
    if (call_game<int32_t>(kSetVSyncCallback, kFrameRoutine, 0u) != 0) trap(kTrapVSyncFailed, kTrapVSyncFailedAt);
    store<uint32_t>(kFrameHook, 0);
    set_interrupt_mask(savedLevel);
}

// irq_enable_source: hangs `handler` (with `priority` and `argument`) on the callback list of interrupt event
// `event` and unmasks the event's sources: the row of the event table (irq_find_slot; trapa #0x32 when there is
// none) names the list (signed byte +2) and the SB_IML2 bits (word +4) - external sources (bits 0-3) go to
// SB_IML2EXT, any others to SB_IML2NRM. Runs at interrupt level 14; the first call also records the vector-table
// base (irq_store_vbr_table_base). Returns the new list node, or 0 for a null handler - in which case the original
// returns early and leaves the interrupt level raised.
uint32_t irq_enable_source(int16_t event, uint32_t handler, uint32_t priority, uint32_t argument) {
    constexpr uint32_t kVbrTableBasePending = 0x0C18A578;   // nonzero until the vector-table base is recorded
    constexpr uint32_t kStoreVbrTableBase = 0x0C0223C8;     // irq_store_vbr_table_base()
    constexpr uint32_t kFindSlot = 0x0C02201A;              // irq_find_slot(event) -> event-table row or 0
    constexpr uint32_t kCallbackAdd = 0x0C02203A;           // util_cb_add(list, handler, priority, argument)
    constexpr uint32_t kRowList = 2, kRowMask = 4;
    constexpr uint32_t kExternalSourceBits = 0xF;
    constexpr uint32_t kIml2Normal = kUncached | reg::kSbIml2Nrm, kIml2External = kUncached | reg::kSbIml2Ext;
    constexpr uint32_t kTrapUnknownEvent = 0x32, kTrapUnknownEventAt = 0x0C02231A;
    constexpr uint32_t kFrameBytes = 28;   // r14, pr, the event, the three arguments and the saved level
    GuestFrame frame(kFrameBytes);
    const uint32_t savedLevel = interrupt_mask();
    set_interrupt_mask(kSetupLevel);
    if (load<uint32_t>(kVbrTableBasePending) != 0) {
        store<uint32_t>(kVbrTableBasePending, 0);
        call_game(kStoreVbrTableBase);
    }
    if (handler == 0) return 0;
    const uint32_t row = call_game<uint32_t>(kFindSlot, event);
    if (row == 0) trap(kTrapUnknownEvent, kTrapUnknownEventAt);
    const uint32_t sources = load<uint32_t>(row + kRowMask);
    const int8_t list = load<int8_t>(row + kRowList);
    if ((sources & kExternalSourceBits) != 0) {
        store<uint32_t>(kIml2External, load<uint32_t>(kIml2External) | sources);
    } else if (sources != 0) {
        store<uint32_t>(kIml2Normal, load<uint32_t>(kIml2Normal) | sources);
    }
    const uint32_t node = call_game<uint32_t>(kCallbackAdd, static_cast<int32_t>(list), handler, priority, argument);
    set_interrupt_mask(savedLevel);
    return node;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C022278, irq_vsync_init, game::engine::irq_vsync_init)
VS2_GAME_FUNCTION(0x0C0222D0, irq_enable_source, game::engine::irq_enable_source)
