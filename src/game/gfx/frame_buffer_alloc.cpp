// Creating a frame-buffer surface in video memory (the graphics library's frame-buffer allocation).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// The surface descriptor the caller passes in and the call fills.
class FrameBufferSurface : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_allocated(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_pixel_code(uint32_t v) const { store<uint32_t>(at(4), v); }       // from the format's table entry
    void set_format(uint32_t v) const { store<uint32_t>(at(8), v); }
    void set_width(uint32_t v) const { store<uint32_t>(at(12), v); }
    void set_height(uint32_t v) const { store<uint32_t>(at(16), v); }
    uint32_t bytes() const { return load<uint32_t>(at(20)); }                  // set by kmiFBalloc
    void set_custom_height(uint32_t v) const { store<uint32_t>(at(24), v); }
    uint32_t video_address() const { return load<uint32_t>(at(28)); }          // set by kmiFBalloc
};

}  // namespace

// Records the request (`surface`, `second`, `height`) in the display block's two-entry ring (0C20F31C + 28, 16-byte
// entries, the entry index at 0C18AB6C toggling between them) together with `custom` (also kept at +24 and in
// 0C23A690) and the fifth argument `clear` (on the stack); sets the frame geometry first when the display block
// asks for it (+84). When the tile accelerator is not in its initialised state (ta_get_init_state other than
// 0x80000000) it records error bit 512 in that state word and returns 0. Otherwise kmiFBalloc allocates the
// display block's frame area (+96) for `surface`; on failure its result is returned. On success the descriptor
// is filled (allocated, the format's pixel code from the six-word table at 0C12B234, the current format 0C23A680,
// the frame width and height, whether the height is custom) and, with `clear` = 1, its video memory is zeroed in
// 2560-byte chunks from a zeroed stack buffer. Returns 0.
int32_t ta_alloc_frame_buffer(uint32_t surface, uint32_t second, uint32_t height, uint32_t custom) {
    constexpr uint32_t kDisplayBlock = FrameGeometry::kAddress;
    constexpr uint32_t kCustomCopy = 24, kRing = 28, kRingEntryBytes = 16;
    constexpr uint32_t kGeometryRequest = 84;     // u32 of the display block: non-zero: set the geometry first
    constexpr uint32_t kFrameArea = 96;           // u32 of the display block: the frame's size for kmiFBalloc
    constexpr uint32_t kRingIndex = 0x0C18AB6C;   // u32: 0 or 1
    constexpr uint32_t kCustomFlag = 0x0C23A690;
    constexpr uint32_t kCurrentFormat = 0x0C23A680;
    constexpr uint32_t kPixelCodes = 0x0C12B234, kPixelCodeWords = 6;
    constexpr uint32_t kSetGeometry = 0x0C04AB40;   // ta_set_frame_geometry(format, custom, height), r14 lent
    constexpr uint32_t kUseCurrentFormat = 255;
    constexpr uint32_t kGetTaState = 0x0C051508;    // ta_get_init_state()
    constexpr uint32_t kTaInitialised = 0x80000000;
    constexpr uint32_t kSetTaStateBits = 0x0C051480, kErrorNotInitialised = 512;
    constexpr uint32_t kFbAlloc = 0x0C054DC0;       // kmiFBalloc(area, surface)
    constexpr uint32_t kWriteVideoMemory = 0x0C058AFC;   // ta_write_fifo_word(offset, source, bytes)
    // The original's frame: five saved registers and pr (24 bytes), the stack copy of `height` (+0), the pixel-code
    // table copied to the stack (+4) and the clearing buffer (+28).
    constexpr uint32_t kFrameBytes = 2612, kTableOffset = 4, kBufferOffset = 28, kChunkBytes = 2560;

    const uint32_t clear = stack_argument<uint32_t>(0);
    const FrameBufferSurface descriptor(surface);
    const FrameGeometry geometry(kDisplayBlock);
    GuestFrame frame(kFrameBytes);
    for (uint32_t word = 0; word < kPixelCodeWords; ++word) {
        store<uint32_t>(frame[kTableOffset + 4 * word], load<uint32_t>(kPixelCodes + 4 * word));
    }

    // The ring entry is located again (from the index word) for every field.
    const auto ringEntry = [&] { return kDisplayBlock + kRing + kRingEntryBytes * load<uint32_t>(kRingIndex); };
    store<uint32_t>(ringEntry() + 0, surface);
    store<uint32_t>(ringEntry() + 4, second);
    store<uint32_t>(ringEntry() + 8, height);
    store<uint32_t>(kDisplayBlock + kCustomCopy, custom);
    store<uint32_t>(ringEntry() + 12, clear);
    store<uint32_t>(kRingIndex, (load<uint32_t>(kRingIndex) + 1) & 1);
    store<uint32_t>(kCustomFlag, custom);

    // The original has `surface` in its r14 here, which the geometry routine saves.
    if (load<uint32_t>(kDisplayBlock + kGeometryRequest) != 0) {
        call_game(kSetGeometry, ContextPointer{surface}, kUseCurrentFormat, custom, height);
    }
    if (call_game<uint32_t>(kGetTaState) != kTaInitialised) {
        call_game(kSetTaStateBits, kErrorNotInitialised);
        return 0;
    }
    const int32_t failure = call_game<int32_t>(kFbAlloc, load<uint32_t>(kDisplayBlock + kFrameArea), surface);
    if (failure != 0) return failure;

    descriptor.set_allocated(1);
    descriptor.set_pixel_code(load<uint32_t>(frame[kTableOffset] + 4 * load<uint32_t>(kCurrentFormat)));
    descriptor.set_format(load<uint32_t>(kCurrentFormat));
    descriptor.set_width(geometry.width());
    descriptor.set_height(geometry.height());
    descriptor.set_custom_height(custom == 1 ? 1 : 0);

    if (clear == 1) {
        for (uint32_t offset = 0; offset < kChunkBytes; offset += 4) store<uint32_t>(frame[kBufferOffset + offset], 0);
        // The size is read again after every chunk.
        for (uint32_t done = 0; done < descriptor.bytes(); done += kChunkBytes) {
            call_game(kWriteVideoMemory, descriptor.video_address() + done, frame[kBufferOffset], kChunkBytes);
        }
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04A960, ta_alloc_frame_buffer, game::gfx::ta_alloc_frame_buffer)
