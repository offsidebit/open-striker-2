// The graphics library's V-blank-in interrupt service: it acknowledges the interrupt, works out the field being
// shown, and - on the frames its divider lets through - watches the four frame slots (see pvr_frame_events.cpp for
// the slot states) for a render or a tile accelerator list that takes too long, then shows the next rendered slot
// and starts the next render. Hardware registers are written in the original's order.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSlotStates = 0x0C23A9A8, kSlotCount = 4;   // s32 per slot
constexpr int32_t kSlotFree = -1, kListsFilling = 2, kRendering = 4, kRendered = 5;

// PVR and system bus registers (through the uncached P2 mirror).
constexpr uint32_t kInterruptStatus = 0xA05F6900;   // SB_ISTNRM
constexpr uint32_t kVblankInBit = 8;                // bit 3: V-blank in (written to acknowledge it)
constexpr uint32_t kSoftReset = 0xA05F8008;         // SOFTRESET
constexpr uint32_t kFbReadControl = 0xA05F8044;     // FB_R_CTRL
constexpr uint32_t kFbWriteControl = 0xA05F8048, kFbWriteStride = 0xA05F804C;
constexpr uint32_t kFbClipX = 0xA05F8068, kFbClipY = 0xA05F806C;
constexpr uint32_t kSpgStatus = 0xA05F810C;         // SPG_STATUS
constexpr uint32_t kFieldNumberBit = 0x400, kFieldNumberShift = 10;
constexpr uint32_t kResetPipeline = 2, kResetPipelineAndMemory = 6;
constexpr uint32_t kDisplayEnable = 1;              // FB_R_CTRL bit 0

// Library state.
constexpr uint32_t kEventFlags = 0x0C23A90C, kVblankSeen = 2;
constexpr uint32_t kVblankCount = 0x0C23A9CC;
constexpr uint32_t kLibraryFlags = 0x0C23A660, kFieldFromHardware = 2;   // bit 1: read the field from SPG_STATUS
constexpr uint32_t kSoftwareField = 0x0C18B0CC;     // the field toggled here when not read from the hardware
constexpr uint32_t kFixedSlot = 0x0C23ABBC;         // the field just worked out
constexpr uint32_t kDisplayFlags = 0x0C23A67C, kFixedBaseMode = 4;
constexpr uint32_t kDividerCount = 0x0C23A83C;      // s32: counts down to the next serviced frame
constexpr uint32_t kDividerReload = 0x0C23A840;
constexpr uint32_t kServiceRequest = 0x0C23AB60;    // non-zero: service the next frame even inside the divider
constexpr uint32_t kServicePaused = 0x0C23A9D8;
constexpr uint32_t kHoldWrites = 0x0C23A9D4;        // non-zero: count frames, then restore the frame buffer writes
constexpr uint32_t kWriteControlShadow = 0x0C23A928, kStrideShadow = 0x0C23A920;
constexpr uint32_t kClipXShadow = 0x0C23A910, kClipYShadow = 0x0C23A914;
constexpr uint32_t kRenderBusy = 0x0C23A864;        // a render is running
constexpr uint32_t kListEndPending = 0x0C23A868;    // a TA list is being filled
constexpr uint32_t kRenderTimeout = 0x0C23A880;     // frames a render may take (0: no watchdog on renders)
constexpr uint32_t kListTimeout = 0x0C23A884;       // frames a list may take
constexpr uint32_t kFbReadControlShadow = 0x0C23A924;
constexpr uint32_t kDummyArgA = 0x0C23AAB8, kDummyArgB = 0x0C23AABC, kDummyFlagSource = 0x0C23A6C4;
constexpr uint32_t kRenderRecoveries = 0x0C23ABB4;
constexpr uint32_t kRenderStartPending = 0x0C23A9D0;

// Watchdog counters (0C23AB64).
class Watchdog : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C23AB64;
    static constexpr uint32_t kRenderTicks = 0;     // frames the current render has taken
    static constexpr uint32_t kListTicks = 4;       // frames the current list has taken
    static constexpr uint32_t kRenderEnds = 8;      // renders ended (finished or abandoned)
    static constexpr uint32_t kListAborts = 12;     // lists abandoned
    static constexpr uint32_t kHoldTicks = 24;      // frames counted while writes are held
    uint32_t get(uint32_t field) const { return bus::load<uint32_t>(at(field)); }
    void set(uint32_t field, uint32_t value) const { bus::store<uint32_t>(at(field), value); }
    uint32_t bump(uint32_t field) const {
        set(field, get(field) + 1);
        return get(field);
    }
};

uint32_t slot_state(uint32_t slot) { return kSlotStates + 4 * slot; }

void reset_pipeline(uint32_t bits) {
    bus::store<uint32_t>(kSoftReset, bits);
    bus::store<uint32_t>(kSoftReset, 0);
}

// Works out the field being shown: from SPG_STATUS, or by toggling the library's own copy.
void update_field() {
    uint32_t field;
    if (bus::load<uint32_t>(kLibraryFlags) & kFieldFromHardware) {
        field = (bus::load<uint32_t>(kSpgStatus) & kFieldNumberBit) >> kFieldNumberShift;
    } else {
        field = (bus::load<uint32_t>(kSoftwareField) + 1) & 1;
        bus::store<uint32_t>(kSoftwareField, field);
    }
    bus::store<uint32_t>(kFixedSlot, field);
}

// Whether this frame is left alone: the second field in fixed-base mode, or a frame inside the divider unless the
// service was requested (the request is consumed). When the divider runs out it is reloaded.
bool frame_skipped() {
    if ((bus::load<uint32_t>(kDisplayFlags) & kFixedBaseMode) == kFixedBaseMode && bus::load<uint32_t>(kFixedSlot) == 1) {
        return true;
    }
    bus::store<uint32_t>(kDividerCount, bus::load<uint32_t>(kDividerCount) - 1);
    if (bus::load<int32_t>(kDividerCount) < 0) {
        bus::store<uint32_t>(kDividerCount, bus::load<uint32_t>(kDividerReload));
        return false;
    }
    if (bus::load<uint32_t>(kServiceRequest) == 0) return true;
    bus::store<uint32_t>(kServiceRequest, 0);
    return false;
}

// A list that has been filling for more than the allowed frames is abandoned: the TA is reset and the slot freed.
void watch_list(const Watchdog& watchdog, uint32_t slot) {
    if (bus::load<int32_t>(slot_state(slot)) != kListsFilling) return;
    if (!(watchdog.bump(Watchdog::kListTicks) > bus::load<uint32_t>(kListTimeout))) return;
    watchdog.bump(Watchdog::kListAborts);
    call::sdk_vblank_clear_flags();
    bus::store<int32_t>(slot_state(slot), kSlotFree);
    bus::store<uint32_t>(kListEndPending, 0);
    watchdog.set(Watchdog::kListTicks, 0);
}

// A render that has run for more than the allowed frames is abandoned: the display is switched off while the
// pipeline and its memory interface are reset, the translucent dummy object is rebuilt for both parities and the
// slot counts as rendered.
void watch_render(const Watchdog& watchdog, uint32_t slot) {
    if (bus::load<int32_t>(slot_state(slot)) == kRendering &&
        watchdog.bump(Watchdog::kRenderTicks) > bus::load<uint32_t>(kRenderTimeout)) {
        watchdog.bump(Watchdog::kRenderEnds);
        bus::store<uint32_t>(kFbReadControl, bus::load<uint32_t>(kFbReadControlShadow) & ~kDisplayEnable);
        reset_pipeline(kResetPipelineAndMemory);
        bus::store<uint32_t>(kFbReadControl, bus::load<uint32_t>(kFbReadControlShadow));
        for (uint32_t parity = 0; parity < 2; ++parity) {
            call::ta_build_region_array(bus::load<uint32_t>(kDummyArgA), bus::load<uint32_t>(kDummyArgB), 0u, 0u, parity,
                                        ~bus::load<uint32_t>(kDummyFlagSource) & 1);
        }
        bus::store<int32_t>(slot_state(slot), kRendered);
        bus::store<uint32_t>(kRenderBusy, 0);
        bus::store<uint32_t>(kRenderRecoveries, bus::load<uint32_t>(kRenderRecoveries) + 1);
        watchdog.set(Watchdog::kRenderTicks, 0);
    }
    watch_list(watchdog, slot);
}

}  // namespace

// pvr_vblank_in_handler: the V-blank-in service (see the top of the file). Returns 1 when the next slot's lists
// could not be sent, else 0.
uint32_t vblank_in_handler() {
    bus::store<uint32_t>(kInterruptStatus, kVblankInBit);
    bus::store<uint32_t>(kEventFlags, bus::load<uint32_t>(kEventFlags) | kVblankSeen);
    bus::store<uint32_t>(kVblankCount, bus::load<uint32_t>(kVblankCount) + 1);
    update_field();
    if (frame_skipped()) return 0;
    if (bus::load<uint32_t>(kServicePaused) != 0) return 0;

    const Watchdog watchdog(Watchdog::kAddress);
    if (bus::load<uint32_t>(kHoldWrites) != 0) {
        constexpr uint32_t kHoldFrames = 16;
        if (watchdog.bump(Watchdog::kHoldTicks) > kHoldFrames) {
            bus::store<uint32_t>(kFbWriteControl, bus::load<uint32_t>(kWriteControlShadow));
            bus::store<uint32_t>(kFbWriteStride, bus::load<uint32_t>(kStrideShadow));
            bus::store<uint32_t>(kFbClipX, bus::load<uint32_t>(kClipXShadow));
            bus::store<uint32_t>(kFbClipY, bus::load<uint32_t>(kClipYShadow));
            bus::store<uint32_t>(kRenderBusy, 0);
            watchdog.set(Watchdog::kHoldTicks, 0);
        }
        return 0;
    }

    // Set, with a service request for the next frame, for every slot still in work (except a render taken as done).
    uint32_t slotBusy = 0;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        const uint32_t state = slot_state(slot);
        if (bus::load<int32_t>(state) < 0) continue;
        if (bus::load<int32_t>(state) & 1) continue;   // lists done, rendered or on display
        if (bus::load<uint32_t>(kRenderTimeout) == 0) {
            // Without a render watchdog a running render is taken as finished at the next serviced frame.
            if (bus::load<int32_t>(state) == kRendering) {
                bus::store<int32_t>(state, kRendered);
                if (bus::load<uint32_t>(kRenderBusy) != 0) watchdog.bump(Watchdog::kRenderEnds);
                bus::store<uint32_t>(kRenderBusy, 0);
                reset_pipeline(kResetPipeline);
                continue;
            }
            bus::store<uint32_t>(kServiceRequest, 1);
            slotBusy = 1;
            watch_list(watchdog, slot);
            continue;
        }
        bus::store<uint32_t>(kServiceRequest, 1);
        slotBusy = 1;
        watch_render(watchdog, slot);
    }
    if ((bus::load<uint32_t>(kRenderBusy) | slotBusy) != 0) return 0;
    call::pvr_show_rendered_slot();
    if (static_cast<uint32_t>(call::ta_start_slot_lists()) == 0) return 1;
    call::pvr_start_render();
    bus::store<uint32_t>(kRenderStartPending, 0);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0580C0, pvr_vblank_in_handler, game::gfx::vblank_in_handler)
