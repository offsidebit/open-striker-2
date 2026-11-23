// Interrupt-time work on the PVR's frame buffers and tile accelerator lists.
//
// The renderer cycles four frame slots whose states live in the int array at 0C23A9A8 (-1: free, 3, 5: rendered,
// -3, 7: on display; the exact meaning of the others is not established). 0C23A9C0 holds the slot the tile
// accelerator is filling. Hardware registers are written in the original's order.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "scene_state.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSlotStates = 0x0C23A9A8, kCurrentSlot = 0x0C23A9C0;
constexpr uint32_t kSlotCount = 4;
constexpr int32_t kSlotFree = -1;

// PVR registers (through the uncached P2 mirror).
constexpr uint32_t kFbReadControl = 0xA05F8044;   // FB_R_CTRL
constexpr uint32_t kFbReadStart1 = 0xA05F8050;    // FB_R_SOF1: start of the displayed (first) field
constexpr uint32_t kFbReadStart2 = 0xA05F8054;    // FB_R_SOF2: start of the second field
constexpr uint32_t kVideoControl = 0xA05F80E8;    // VO_CONTROL
constexpr uint32_t kTaWritePointer = 0xA05F8138;  // the tile accelerator's current object write address
constexpr uint32_t kSoftReset = 0xA05F8008, kStartRender = 0xA05F8014, kParamBase = 0xA05F8020;
constexpr uint32_t kRegionBase = 0xA05F802C, kFbWriteControl = 0xA05F8048, kFbWriteStride = 0xA05F804C;
constexpr uint32_t kFbWriteStart = 0xA05F8060, kFbClipX = 0xA05F8068, kFbClipY = 0xA05F806C;
constexpr uint32_t kBackgroundDepth = 0xA05F8088, kBackgroundTagRegister = 0xA05F808C, kSpgControl = 0xA05F80F4;
constexpr uint32_t kTaListBase = 0xA05F8124, kTaIspBase = 0xA05F8128, kTaListLimit = 0xA05F812C;
constexpr uint32_t kTaIspLimit = 0xA05F8130, kTaListInit = 0xA05F8144, kTaNextBlockInit = 0xA05F8164;
constexpr uint32_t kTimerCount = 0xFFD8000C;            // TMU channel 0 count (counts down)
constexpr uint32_t kListEndPending = 0x0C23A868;        // a TA list is being filled
constexpr uint32_t kTimeStart = 0x0C23ABAC;

constexpr uint32_t kDisplayFlags = 0x0C23A67C, kFixedBaseSelect = 0x2C, kFixedBase = 0x20;
constexpr uint32_t kFrameBases = 0x0C23A990;            // frame buffer base per slot parity
constexpr uint32_t kFixedSlot = 0x0C23ABBC;             // the slot whose base is used in fixed-base mode
constexpr uint32_t kHoldBase = 0x0C23A690;              // 1: leave the frame buffer addresses alone
constexpr uint32_t kBackgroundTag = 0x0C23A810;         // ISP_BACKGND_T shadow (ISP_BACKGND_D shadow just before)
constexpr uint32_t kSlotLists = 0x0C23AACC, kSlotListBytes = 32;   // per parity: region (+0), lists (+20, +24)

uint32_t slot_state_address(uint32_t slot) { return kSlotStates + 4 * slot; }

}  // namespace

// Shows the first frame slot that has been rendered (state 5, or -3): marks it on display (7) and points the
// display at its frame buffer - the base addresses 0C23A990/0C23A994 when the display flags 0C23A67C select it
// (bit 0 clear and bits 0x2C == 0x20), else the slot's (even/odd) base for both fields, unless 0C23A690 is 1 -
// plus the field offsets 0C23A874/0C23A878. A pending FB_R_CTRL/VO_CONTROL change (0C23A904 == 1) is applied
// with it. (The original then tests the slot state for -3 again, after setting it to 7; the test is kept.)
void pvr_show_rendered_slot() {
    constexpr int32_t kRendered = 5, kRenderedAlt = -3, kOnDisplay = 7;
    constexpr uint32_t kBaseFirst = kFrameBases, kBaseSecond = kFrameBases + 4;
    constexpr uint32_t kOffsetFirst = 0x0C23A874, kOffsetSecond = 0x0C23A878;
    constexpr uint32_t kPendingVideo = 0x0C23A904, kPendingVideoControl = 0x0C23A960;
    constexpr uint32_t kPendingFbControl = 0x0C23A924;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        const uint32_t state = slot_state_address(slot);
        if (load<int32_t>(state) != kRendered && load<int32_t>(state) != kRenderedAlt) continue;
        store<int32_t>(state, kOnDisplay);
        const uint32_t flags = load<uint32_t>(kDisplayFlags);
        // (The original also tests a register it set to 1 at entry; that test is always true.)
        if ((flags & 1) != 1 && (load<uint32_t>(kDisplayFlags) & kFixedBaseSelect) == kFixedBase) {
            store<uint32_t>(kFbReadStart1, load<uint32_t>(kBaseFirst) + load<uint32_t>(kOffsetFirst));
            store<uint32_t>(kFbReadStart2, load<uint32_t>(kBaseSecond) + load<uint32_t>(kOffsetSecond));
        } else if (load<int32_t>(kHoldBase) != 1) {
            const uint32_t base = kBaseFirst + 4 * (slot & 1);
            store<uint32_t>(kFbReadStart1, load<uint32_t>(base) + load<uint32_t>(kOffsetFirst));
            store<uint32_t>(kFbReadStart2, load<uint32_t>(base) + load<uint32_t>(kOffsetSecond));
        }
        if (load<int32_t>(state) != kRenderedAlt && load<int32_t>(kPendingVideo) == 1) {
            store<uint32_t>(kVideoControl, load<uint32_t>(kPendingVideoControl));
            store<uint32_t>(kFbReadControl, load<uint32_t>(kPendingFbControl));
            store<uint32_t>(kPendingVideo, 0);
        }
        return;
    }
}

// After the tile accelerator finished a list for the current slot (unless that slot is free): flags the event
// (bit 0x20 of 0C23A90C and slot state 3) when 0C23A9D4 is clear, records the TA write pointer for the slot's
// parity, sets the ISP_BACKGND_T shadow 0C23A810 to the tag of that position (relative to the slot's list base)
// and copies the 48-word background polygon 0C23A700 there. Always clears 0C23A868 and stores the time spent
// (0C23ABAC minus the TMU0 count) in 0C23ABB0.
void ta_place_background_polygon() {
    constexpr uint32_t kEventSeen = 0x0C23A9D4, kEventFlags = 0x0C23A90C, kEventFlag = 0x20;
    constexpr int32_t kSlotListDone = 3;
    constexpr uint32_t kPointerFromHardware = 0x0C23A660;   // bit 0: read the pointer from the TA, not the table
    constexpr uint32_t kListBase = kSlotLists + 20, kListPointer = kSlotLists + 24;
    constexpr uint32_t kRecordedPointers = 0x0C23AB88;
    constexpr uint32_t kBackgroundTagSource = 0x0C23A808;
    constexpr uint32_t kTagKeep = 0xFF000000, kTagAddressMask = 0x00FFFFF8;
    constexpr uint32_t kVideoMemory = 0xA5000000;           // texture memory, uncached
    constexpr uint32_t kBackgroundPolygon = 0x0C23A700, kBackgroundWords = 48;
    constexpr uint32_t kTimeSpent = 0x0C23ABB0;

    if (load<int32_t>(slot_state_address(load<uint32_t>(kCurrentSlot))) != kSlotFree) {
        if (load<uint32_t>(kEventSeen) == 0) {
            store<uint32_t>(kEventFlags, load<uint32_t>(kEventFlags) | kEventFlag);
            store<int32_t>(slot_state_address(load<uint32_t>(kCurrentSlot)), kSlotListDone);
        }
        const uint32_t parity_offset = (load<uint32_t>(kCurrentSlot) & 1) * kSlotListBytes;
        const bool from_hardware = (load<uint32_t>(kPointerFromHardware) & 1) != 0;
        const uint32_t pointer =
            from_hardware ? load<uint32_t>(kTaWritePointer) : load<uint32_t>(kListPointer + parity_offset);
        store<uint32_t>(kRecordedPointers + 4 * (load<uint32_t>(kCurrentSlot) & 1), load<uint32_t>(kTaWritePointer));
        const uint32_t keep = load<uint32_t>(kBackgroundTagSource) & kTagKeep;
        const uint32_t list = load<uint32_t>(kListBase + (load<uint32_t>(kCurrentSlot) & 1) * kSlotListBytes);
        store<uint32_t>(kBackgroundTag, keep | (((pointer - list) << 1) & kTagAddressMask));
        for (uint32_t i = 0; i < kBackgroundWords; ++i) {
            store<uint32_t>(pointer + kVideoMemory + 4 * i, load<uint32_t>(kBackgroundPolygon + 4 * i));
        }
        // The renderer clears the frame to the colour of the polygon's first vertex.
        uint32_t polygon[kBackgroundWords];
        for (uint32_t i = 0; i < kBackgroundWords; ++i) polygon[i] = load<uint32_t>(kBackgroundPolygon + 4 * i);
        render::scene_set_background(list, polygon);
    }
    store<uint32_t>(kListEndPending, 0);
    const uint32_t count = load<uint32_t>(kTimerCount);
    store<uint32_t>(kTimeSpent, load<uint32_t>(kTimeStart) - count);
}

// Starts rendering the first slot whose tile accelerator lists are complete (state 3) when no render is running
// (0C23A864 clear): first builds the pending translucent dummy object for its parity (ta_build_region_array, when the
// parity's bit is set in 0C23A81C, which it then clears), marks the slot rendering (4), resets the core if
// asked to (0C23A660 bit 4), programs the region/parameter bases, the frame buffer start (unless held), the
// background plane, clipping, stride and write control from their shadows, the SPG control in fixed-base mode,
// records the start time and slot, and writes STARTRENDER.
void pvr_start_render() {
    constexpr int32_t kListsDone = 3, kRendering = 4;
    constexpr uint32_t kRenderBusy = 0x0C23A864;
    constexpr uint32_t kDummyPending = 0x0C23A81C, kDummyParityMask = 3;
    constexpr uint32_t kBuildRegionArray = 0x0C058F60;  // ta_build_region_array(width, height, 0, 1, [parity, order])
    constexpr uint32_t kDummyArgA = 0x0C23AAB8, kDummyArgB = 0x0C23AABC, kDummyFlagSource = 0x0C23A6C4;
    constexpr uint32_t kResetFlags = 0x0C23A660, kResetCore = 0x10, kSoftResetCore = 2;
    constexpr uint32_t kBackgroundDepthShadow = kBackgroundTag - 4, kDepthMask = 0xFFFFFFF0;
    constexpr uint32_t kClipXShadow = 0x0C23A910, kClipYShadow = 0x0C23A914;
    constexpr uint32_t kStrideShadow = 0x0C23A920, kWriteControlShadow = 0x0C23A928;
    constexpr uint32_t kPassCounter = 0x0C23AB64;
    constexpr uint32_t kSpgSelect = 0xFFFFFFED, kSpgShadow = 0x0C23A95C;
    constexpr uint32_t kSpgFixedSlot0 = 0x00020000, kSpgOtherSlot = 0x00060000;
    constexpr uint32_t kRenderStart = 0x0C23ABA4, kRenderSlot = 0x0C23A9BC, kRenderStarted = 0x0C23ABB8;
    constexpr uint32_t kFrameBytes = 36;  // seven saved registers, pr and the parity bit local
    GuestFrame frame(kFrameBytes);
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        if (load<int32_t>(slot_state_address(slot)) != kListsDone) continue;
        if (load<uint32_t>(kRenderBusy) != 0) continue;
        const uint32_t parity = slot & 1;
        store<uint32_t>(frame[0], parity + 1);
        if (load<uint32_t>(kDummyPending) & (parity + 1)) {
            {
                GuestFrame arguments(8);
                store<uint32_t>(arguments[0], parity);
                store<uint32_t>(arguments[4], ~load<uint32_t>(kDummyFlagSource) & 1);
                call_game(kBuildRegionArray, load<uint32_t>(kDummyArgA), load<uint32_t>(kDummyArgB), 0, 1);
            }
            const uint32_t done = ~load<uint32_t>(frame[0]);
            store<uint32_t>(kDummyPending, done & load<uint32_t>(kDummyPending) & kDummyParityMask);
        }
        store<uint32_t>(kRenderBusy, 1);
        store<int32_t>(slot_state_address(slot), kRendering);
        if (load<uint32_t>(kResetFlags) & kResetCore) {
            store<uint32_t>(kSoftReset, kSoftResetCore);
            store<uint32_t>(kSoftReset, 0);
        }
        const TaBuffers slot_buffers(kSlotLists + parity * kSlotListBytes);
        store<uint32_t>(kRegionBase, slot_buffers.region_base());
        store<uint32_t>(kParamBase, slot_buffers.isp_base());
        if (load<int32_t>(kHoldBase) != 1) {
            // (The original also tests a register it set to 1 at entry; that test is always true.)
            const bool fixed = (load<uint32_t>(kDisplayFlags) & 1) != 1 &&
                               (load<uint32_t>(kDisplayFlags) & kFixedBaseSelect) == kFixedBase;
            const uint32_t base = fixed ? load<uint32_t>(kFrameBases + 4 * load<uint32_t>(kFixedSlot))
                                        : load<uint32_t>(kFrameBases + 4 * parity);
            store<uint32_t>(kFbWriteStart, base);
        }
        store<uint32_t>(kBackgroundTagRegister, load<uint32_t>(kBackgroundTag));
        store<uint32_t>(kBackgroundDepth, load<uint32_t>(kBackgroundDepthShadow) & kDepthMask);
        store<uint32_t>(kFbClipX, load<uint32_t>(kClipXShadow));
        store<uint32_t>(kFbClipY, load<uint32_t>(kClipYShadow));
        store<uint32_t>(kFbWriteStride, load<uint32_t>(kStrideShadow));
        store<uint32_t>(kFbWriteControl, load<uint32_t>(kWriteControlShadow));
        store<uint32_t>(kPassCounter, 0);
        if ((load<uint32_t>(kDisplayFlags) & kSpgSelect) == kFixedBase) {
            const uint32_t mode = load<uint32_t>(kFixedSlot) == 0 ? kSpgFixedSlot0 : kSpgOtherSlot;
            store<uint32_t>(kSpgControl, load<uint32_t>(kSpgShadow) | mode);
        }
        store<uint32_t>(kRenderStart, load<uint32_t>(kTimerCount));
        store<uint32_t>(kRenderSlot, slot);
        store<uint32_t>(kRenderStarted, 1);
        store<int32_t>(kStartRender, -1);
        return;
    }
}

// Starts the tile accelerator on the first slot whose lists are queued (state 1) while no list is being filled:
// marks it filling (2) and current, records the start time, resets the TA, programs its list and ISP buffers for
// the slot's parity and initialises the list, then sends each of the five queued list blocks (opaque,
// opaque modifier, translucent, translucent modifier, punch-through; a non-zero length in the tables at
// 0C23AA2C + 16 * list selects one) to the TA FIFO - lists 1 and 3 preceded by the shared header block when
// 0C23AA90 is 1, with its list type patched in. Returns 0 when a send fails (256), else 1.
int32_t ta_start_slot_lists() {
    constexpr int32_t kQueued = 1, kFilling = 2;
    constexpr uint32_t kTaFifo = 0x10000000, kSendBurst = 16;
    // ta_dma_send_block(fifo, source, length, burst, [&status]): 256 on failure.
    constexpr uint32_t kSendBlock = 0x0C0546A0;
    constexpr int32_t kSendFailed = 256;
    constexpr uint32_t kSoftResetTa = 1, kListInitStart = 0x80000000;
    constexpr uint32_t kListsSent = 0x0C23A9C4, kListWordA = 0x0C23A9C8, kListWordB = 0x0C23AB68;
    constexpr uint32_t kListLengths = 0x0C23AA2C, kListSources = 0x0C23A9DC, kListTableBytes = 16;
    constexpr uint32_t kListHeaderBytes = 32;  // skipped at the start of each queued block
    constexpr uint32_t kSharedHeaderEnabled = 0x0C23AA90, kSharedHeader = 0x0C23AA94, kSharedHeaderLength = 0x0C23AA98;
    constexpr uint32_t kListTypeKeep = 0xF0FFFFFF, kListTypeModifierA = 0x01000000, kListTypeModifierB = 0x03000000;
    constexpr uint32_t kFrameBytes = 40;  // seven saved registers, pr, the send status and the parity
    GuestFrame frame(kFrameBytes);
    const uint32_t status = frame[0], parity_local = frame[4];
    const auto send = [status](uint32_t source, uint32_t length) {
        GuestFrame arguments(4);
        store<uint32_t>(arguments[0], status);
        return call_game<int32_t>(kSendBlock, kTaFifo, source, length, kSendBurst) != kSendFailed;
    };
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        if (load<int32_t>(slot_state_address(slot)) != kQueued) continue;
        if (load<uint32_t>(kListEndPending) != 0) continue;
        store<uint32_t>(kListEndPending, 1);
        store<int32_t>(slot_state_address(slot), kFilling);
        store<uint32_t>(kCurrentSlot, slot);
        store<uint32_t>(parity_local, slot & 1);
        store<uint32_t>(kTimeStart, load<uint32_t>(kTimerCount));
        store<uint32_t>(kSoftReset, kSoftResetTa);
        store<uint32_t>(kSoftReset, 0);
        const TaBuffers buffers(kSlotLists + load<uint32_t>(parity_local) * kSlotListBytes);
        store<uint32_t>(kTaListBase, buffers.list_base());
        store<uint32_t>(kTaListLimit, buffers.list_limit());
        store<uint32_t>(kTaIspBase, buffers.isp_base());
        store<uint32_t>(kTaIspLimit, buffers.isp_limit());
        store<uint32_t>(kTaNextBlockInit, buffers.next_block_init());
        store<uint32_t>(kTaListInit, kListInitStart);
        load<uint32_t>(kTaListInit);  // read back, as the original does
        store<uint32_t>(kListsSent, 0);
        store<uint32_t>(kListWordA, 0);
        store<uint32_t>(kListWordB, 0);

        const uint32_t index = 4 * slot;
        const auto length = [index](uint32_t list) {
            return load<uint32_t>(kListLengths + list * kListTableBytes + index);
        };
        const auto source = [index](uint32_t list) {
            return load<uint32_t>(kListSources + list * kListTableBytes + index);
        };
        const auto send_list = [&](uint32_t list) { return send(source(list), length(list) + kListHeaderBytes); };
        const auto send_shared_header = [&](uint32_t list_type) {
            const uint32_t header = load<uint32_t>(kSharedHeader);
            store<uint32_t>(header, (load<uint32_t>(load<uint32_t>(kSharedHeader)) & kListTypeKeep) | list_type);
            return send(load<uint32_t>(kSharedHeader), load<uint32_t>(kSharedHeaderLength));
        };
        const auto mark_sent = [](uint32_t bit) { store<uint32_t>(kListsSent, load<uint32_t>(kListsSent) | bit); };

        if (length(0) != 0) {
            mark_sent(0x01);
            if (!send(source(0), length(0) + kListHeaderBytes)) return 0;
        }
        if (length(1) != 0) {
            mark_sent(0x02);
            if (load<int32_t>(kSharedHeaderEnabled) == 1 && !send_shared_header(kListTypeModifierA)) return 0;
            if (!send_list(1)) return 0;
        }
        if (length(2) != 0) {
            mark_sent(0x04);
            if (!send_list(2)) return 0;
        }
        if (length(3) != 0) {
            mark_sent(0x08);
            if (load<int32_t>(kSharedHeaderEnabled) == 1 && !send_shared_header(kListTypeModifierB)) return 0;
            if (!send_list(3)) return 0;
        }
        if (length(4) != 0) {
            mark_sent(0x10);
            if (!send_list(4)) return 0;
        }
        return 1;
    }
    return 1;
}

// Bytes of object pointer buffer needed for `tiles` tiles: the block sizes (in words, from the table 0C18B0D0) of
// the five list types' block size codes at 0C23AB0C, summed, times the tile count, times four. The product goes
// through MACL.
uint32_t ta_object_buffer_bytes(uint32_t tiles) {
    constexpr uint32_t kBlockSizeCodes = 0x0C23AB0C, kBlockWords = 0x0C18B0D0, kListTypes = 5;
    uint32_t words = 0;
    for (uint32_t list = 0; list < kListTypes; ++list) {
        words += load<uint32_t>(kBlockWords + 4 * load<uint32_t>(kBlockSizeCodes + 4 * list));
    }
    return multiply_32(tiles, words) << 2;
}

// Programs the tile accelerator for a frame of `width` x `height` tiles in the buffers of `parity`: object list
// and ISP parameter bases and limits, the global tile clip, the allocation control (each list type's block size
// code, the list direction bit at 16 - or at 20 with a fifth list size at 16 in mode 6 of 0C23A65C) and the
// list initialisation.
void pvr_set_tile_regs(uint32_t width, uint32_t height, uint32_t parity) {
    constexpr uint32_t kWriteRegister = 0x0C058AC4;  // pvr_write_reg(offset, value)
    constexpr uint32_t kOlBase = 0x124, kOlLimit = 0x12C, kIspBase = 0x128, kIspLimit = 0x130;
    constexpr uint32_t kGlobalTileClip = 0x13C, kAllocControl = 0x140, kListInit = 0x144;
    constexpr uint32_t kListInitStart = 0x80000000;
    constexpr uint32_t kBlockSizeCodes = 0x0C23AB0C, kDirection = 0x0C23AB08, kAllocMode = 0x0C23A65C;
    constexpr int32_t kModeWithFifthList = 6;
    constexpr uint32_t kFrameBytes = 24;  // two saved registers, pr and the three arguments
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], width);
    store<uint32_t>(frame[4], height);
    store<uint32_t>(frame[8], parity);
    const TaBuffers buffers(kSlotLists + parity * kSlotListBytes);
    call_game(kWriteRegister, kOlBase, buffers.list_base());
    call_game(kWriteRegister, kOlLimit, buffers.list_limit());
    call_game(kWriteRegister, kIspBase, buffers.isp_base());
    call_game(kWriteRegister, kIspLimit, buffers.isp_limit());
    call_game(kWriteRegister, kGlobalTileClip, ((load<uint32_t>(frame[4]) - 1) << 16) + load<uint32_t>(frame[0]) - 1);
    const auto code = [](uint32_t list) { return load<uint32_t>(kBlockSizeCodes + 4 * list) & 3; };
    uint32_t control = code(0) | code(1) << 4 | code(2) << 8 | code(3) << 12;
    if (load<int32_t>(kAllocMode) == kModeWithFifthList) {
        control |= (load<uint32_t>(kDirection) & 1) << 20;
        control |= code(4) << 16;
    } else {
        control |= (load<uint32_t>(kDirection) & 1) << 16;
    }
    call_game(kWriteRegister, kAllocControl, control);
    call_game(kWriteRegister, kListInit, kListInitStart);
}

// Computes the object pointer buffer size for the list block size codes packed in `codes` (two bits each at
// 21, 17, 19, 23 and 25) and stores it at 0C20F380: (sum of their block sizes from the table 0C12B520, in
// words, times 4, plus 24) times the tile count 0C23AAB8 x 0C23AABC - doubled or, when 0C23AAC0 is set,
// quadrupled when 0C23A660 has bit 0x20. The table is copied to the frame first, as the original does; the
// products go through MACL.
void ta_store_object_buffer_size(uint32_t codes) {
    constexpr uint32_t kBlockSizes = 0x0C12B520, kSizeCodeCount = 4;
    constexpr uint32_t kTilesX = 0x0C23AAB8, kTilesY = 0x0C23AABC;
    constexpr uint32_t kBufferFlags = 0x0C23A660, kMultipleBuffers = 0x20, kQuadBuffers = 0x0C23AAC0;
    constexpr uint32_t kBufferSize = 0x0C20F380;
    constexpr uint32_t kTileOverhead = 24;
    constexpr uint32_t kFrameBytes = 28;  // three code locals and the copied size table
    GuestFrame frame(kFrameBytes);
    const uint32_t sizes = frame[12];
    for (uint32_t i = 0; i < kSizeCodeCount; ++i) store<uint32_t>(sizes + 4 * i, load<uint32_t>(kBlockSizes + 4 * i));
    const auto code = [codes](uint32_t shift) { return (codes >> shift) & 3; };
    store<uint32_t>(frame[4], code(17));
    store<uint32_t>(frame[0], code(21));
    store<uint32_t>(frame[8], code(23));
    uint32_t tiles = multiply_32(load<uint32_t>(kTilesY), load<uint32_t>(kTilesX));
    if (load<uint32_t>(kBufferFlags) & kMultipleBuffers) {
        tiles = load<uint32_t>(kQuadBuffers) != 0 ? tiles << 2 : tiles + tiles;
    }
    const auto size_of = [sizes](uint32_t size_code) { return load<uint32_t>(sizes + 4 * size_code); };
    uint32_t words = size_of(load<uint32_t>(frame[4]));
    words += size_of(code(19));
    words += size_of(load<uint32_t>(frame[0]));
    words += size_of(load<uint32_t>(frame[8]));
    words += size_of(code(25));
    store<uint32_t>(kBufferSize, multiply_32(tiles, (words << 2) + kTileOverhead));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C057A70, pvr_show_rendered_slot, game::gfx::pvr_show_rendered_slot)
VS2_GAME_FUNCTION(0x0C05841E, ta_place_background_polygon, game::gfx::ta_place_background_polygon)
VS2_GAME_FUNCTION(0x0C057E4A, pvr_start_render, game::gfx::pvr_start_render)
VS2_GAME_FUNCTION(0x0C057BA0, ta_start_slot_lists, game::gfx::ta_start_slot_lists)
VS2_GAME_FUNCTION(0x0C058D40, ta_object_buffer_bytes, game::gfx::ta_object_buffer_bytes)
VS2_GAME_FUNCTION(0x0C058D7C, pvr_set_tile_regs, game::gfx::pvr_set_tile_regs)
VS2_GAME_FUNCTION(0x0C050F64, ta_store_object_buffer_size, game::gfx::ta_store_object_buffer_size)
