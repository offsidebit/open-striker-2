// Binding the two render target surfaces and bringing the tile accelerator up to date from the display block
// (0C20F31C), which records what was asked for: the TA set-up words (+0..+16, +88), the custom-height flag (+24),
// the two frame buffer requests (+28 and +44, 16 bytes each, see ta_alloc_frame_buffer), the render target
// arguments (+60, +64, +68) and the state handed to the TA re-initialisation (+84).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDisplayBlock = 0x0C20F31C;
constexpr uint32_t kSetupWords = 0, kCustomHeight = 24, kFrameRequests = 28, kFrameRequestBytes = 16;
constexpr uint32_t kSecondFrameRequest = 44, kFirstTarget = 60, kSecondTarget = 64, kTargetWord = 68;
constexpr uint32_t kInitState = 84, kListSetupWord = 88;

constexpr uint32_t kSetupLists = 0x0C04FCEE;       // sub_0c04fcee(a, b, c, d, [e]) -> 0 or an error
constexpr uint32_t kSetupListsAlt = 0x0C050200;    // sub_0c050200(a, b) -> 0 or an error (returns the r12 it gets)
constexpr uint32_t kAllocFrameBuffer = 0x0C04A960; // ta_alloc_frame_buffer(surface, second, height, custom, [clear])
constexpr uint32_t kBindTargets = 0x0C04B8F6;      // ta_bind_render_targets(first, second, custom, word)
constexpr uint32_t kReinitialise = 0x0C051300;     // ta_reinitialise(state), reads r12 (see below)
constexpr uint32_t kGetTaState = 0x0C051508;       // ta_get_init_state()
constexpr uint32_t kSetTaStateBits = 0x0C051480;   // sub_0c051480(bits) -> the resulting state
constexpr uint32_t kTaStateWord = 0x0C051500;      // sub_0c051500(word)
constexpr uint32_t kWriteRegister = 0x0C058AC4;    // pvr_write_reg(offset, value)
constexpr uint32_t kReadRegister = 0x0C058AF6;     // pvr_read_reg(offset)

constexpr uint32_t kTaInitialised = 0x80000000;

// PVR register offsets.
constexpr uint32_t kSoftReset = 0x08, kFbReadStart1 = 0x50, kFbReadStart2 = 0x54;
constexpr uint32_t kFbWriteStart1 = 0x60, kFbWriteStart2 = 0x64;
constexpr uint32_t kTaListBase = 0x124, kTaIspBase = 0x128, kTaListLimit = 0x12C, kTaIspLimit = 0x130;
constexpr uint32_t kTaListInit = 0x144, kTaNextBlockInit = 0x164;
constexpr uint32_t kListInitStart = 0x80000000;

// Per-parity TA buffers (see ta_list_options.cpp).
constexpr uint32_t kBuffers = 0x0C23AAC8, kParityBytes = 32;
constexpr uint32_t kListBase = 12, kListLimit = 16, kNextBlockInit = 20, kIspBase = 24, kIspLimit = 28;

constexpr uint32_t kSingleBuffer = 0x0C23A9A0;     // 1: single-buffer mode
constexpr uint32_t kAlwaysStartLists = 0x0C18AD48;
constexpr uint32_t kFillingSlot = 0x0C23A9B8, kCurrentSlot = 0x0C23A9C0, kSlotStates = 0x0C23A9A8;
constexpr uint32_t kRenderStartPending = 0x0C23A9D0;
constexpr uint32_t kListWordA = 0x0C23A9C8, kListsSent = 0x0C23A9C4, kEnabledLists = 0x0C23AAC4;

constexpr uint32_t kFrameBases = 0x0C23A990;       // frame buffer base per parity, then their offsets at +8/+12
constexpr uint32_t kReadStart1 = 0x0C23A92C, kReadStart2 = 0x0C23A930;   // FB_R_SOF1/2 shadows
constexpr uint32_t kHoldBase = 0x0C23A690;         // the custom-height flag, also "leave the bases alone"
constexpr uint32_t kFieldOffset1 = 0x0C23A874, kFieldOffset2 = 0x0C23A878;
constexpr uint32_t kPendingVideo = 0x0C23A904, kTargetWordCopy = 0x0C23A844;

// Render target surface fields.
constexpr uint32_t kSurfaceFormat = 24, kSurfaceSize = 20, kSurfaceBase = 28;

constexpr int32_t kErrorNoTarget = 14, kErrorFormatMismatch = 15, kErrorSizeMismatch = 16;

uint32_t display_word(uint32_t offset) { return load<uint32_t>(kDisplayBlock + offset); }

// Lends a value to a callee-saved register a callee reads as a hidden input, as the original had it there, and
// restores the register afterwards (the original saved and restored it around its own body).
class LentRegister {
public:
    LentRegister(uint32_t index, uint32_t value) : index_(index), saved_(g_cpu.r[index]) { g_cpu.r[index] = value; }
    ~LentRegister() { g_cpu.r[index_] = saved_; }
    LentRegister(const LentRegister&) = delete;
    LentRegister& operator=(const LentRegister&) = delete;

private:
    uint32_t index_, saved_;
};

}  // namespace

// ta_reinitialise: redoes the TA set-up the display block records. State 1 re-runs sub_0c04fcee on the set-up
// words, state 2 sub_0c050200 (which gets this function's own r12 unchanged, as in the original: the native code
// never touches it); then the recorded frame buffers are allocated again (one when both requests are the same
// surface) and the render targets bound. In single-buffer mode (or with 0C18AD48 = 1) the filling slot becomes
// the current one, its state is cleared and the TA is reset and pointed at the slot parity's buffers. Returns the
// first error, else 0.
int32_t ta_reinitialise(uint32_t state) {
    GuestFrame frame(36);   // r8..r14, pr and the state
    store<uint32_t>(frame[0], state);
    uint32_t requests = 2;
    if (state == 1) {
        PushedWords fifth{display_word(kSetupWords + 16)};
        const uint32_t error = call_game<uint32_t>(kSetupLists, display_word(kSetupWords),
                                                   display_word(kSetupWords + 4), display_word(kSetupWords + 8),
                                                   display_word(kSetupWords + 12));
        if (error != 0) return static_cast<int32_t>(error);
    }
    if (load<uint32_t>(frame[0]) == 2) {
        const uint32_t error =
            call_game<uint32_t>(kSetupListsAlt, display_word(kSetupWords), display_word(kListSetupWord));
        if (error != 0) return static_cast<int32_t>(error);
    }
    if (display_word(kFrameRequests) == display_word(kSecondFrameRequest)) requests = 1;
    for (uint32_t index = 0; index < requests; ++index) {
        const uint32_t request = kDisplayBlock + kFrameRequests + kFrameRequestBytes * index;
        PushedWords clear{load<uint32_t>(request + 12)};
        const uint32_t error = call_game<uint32_t>(kAllocFrameBuffer, load<uint32_t>(request),
                                                   load<uint32_t>(request + 4), load<uint32_t>(request + 8),
                                                   display_word(kCustomHeight));
        if (error != 0) return static_cast<int32_t>(error);
    }
    const int32_t result = call_game<int32_t>(kBindTargets, display_word(kFirstTarget), display_word(kSecondTarget),
                                              display_word(kCustomHeight), display_word(kTargetWord));
    if (result != 0) return result;
    if (load<uint32_t>(kSingleBuffer) != 1 && load<uint32_t>(kAlwaysStartLists) != 1) return result;

    store<uint32_t>(kCurrentSlot, load<uint32_t>(kFillingSlot));
    store<uint32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), 0);
    store<uint32_t>(kRenderStartPending, 1);
    store<uint32_t>(frame[0], load<uint32_t>(kFillingSlot) & 1);
    call_game(kWriteRegister, kSoftReset, 1);
    call_game(kWriteRegister, kSoftReset, 0);
    const uint32_t buffers = kBuffers + kParityBytes * load<uint32_t>(frame[0]);
    call_game(kWriteRegister, kTaListBase, load<uint32_t>(buffers + kListBase));
    call_game(kWriteRegister, kTaListLimit, load<uint32_t>(buffers + kListLimit));
    call_game(kWriteRegister, kTaIspBase, load<uint32_t>(buffers + kIspBase));
    call_game(kWriteRegister, kTaIspLimit, load<uint32_t>(buffers + kIspLimit));
    call_game(kWriteRegister, kTaNextBlockInit, load<uint32_t>(buffers + kNextBlockInit));
    call_game(kWriteRegister, kTaListInit, kListInitStart);
    call_game(kReadRegister, kTaListInit);   // read back, the value is not used
    store<uint32_t>(kListWordA, 0);
    store<uint32_t>(kListsSent, load<uint32_t>(kEnabledLists));
    return result;
}

// ta_bind_render_targets: records the two render target surfaces, the custom-height flag and `word` in the display
// block. When the TA is initialised both surfaces must have the same format (+24) and size (+20); their bases
// (+28) become the frame buffer bases, written to FB_W_SOF1/2, and the display reads the first one (both fields,
// or the second field from the second surface with custom height, which also clears the field offsets). Otherwise
// the TA state bits 2048 are set and, when that gives 2816, the TA is re-initialised from the display block.
// Returns 0, the re-initialisation's result, or 14 (no surface), 15 (format) or 16 (size).
int32_t ta_bind_render_targets(uint32_t first, uint32_t second, uint32_t custom, uint32_t word) {
    GuestFrame frame(32);   // r9..r14, pr and `word`
    store<uint32_t>(frame[0], word);
    if (first == 0 || second == 0) return kErrorNoTarget;
    store<uint32_t>(kDisplayBlock + kFirstTarget, first);
    store<uint32_t>(kDisplayBlock + kSecondTarget, second);
    store<uint32_t>(kDisplayBlock + kTargetWord, load<uint32_t>(frame[0]));
    store<uint32_t>(kDisplayBlock + kCustomHeight, custom);
    store<uint32_t>(kHoldBase, custom);
    if (call_game<uint32_t>(kGetTaState) != kTaInitialised) {
        constexpr uint32_t kRequestBits = 2048, kReady = 2816;
        if (call_game<uint32_t>(kSetTaStateBits, kRequestBits) != kReady) return 0;
        call_game(kTaStateWord, kTaInitialised);
        // The original has the display block's address in r12 here; ta_reinitialise passes it on.
        const LentRegister displayBlock(12, kDisplayBlock);
        return call_game<int32_t>(kReinitialise, display_word(kInitState));
    }
    if (load<uint32_t>(first + kSurfaceFormat) != load<uint32_t>(second + kSurfaceFormat)) return kErrorFormatMismatch;
    if (load<uint32_t>(first + kSurfaceSize) != load<uint32_t>(second + kSurfaceSize)) return kErrorSizeMismatch;
    store<uint32_t>(kFrameBases, load<uint32_t>(first + kSurfaceBase));
    store<uint32_t>(kFrameBases + 8, 0);
    store<uint32_t>(kFrameBases + 4, load<uint32_t>(second + kSurfaceBase));
    store<uint32_t>(kFrameBases + 12, 0);
    call_game(kWriteRegister, kFbReadStart1, load<uint32_t>(kReadStart1));
    call_game(kWriteRegister, kFbReadStart2, load<uint32_t>(kReadStart1));
    call_game(kWriteRegister, kFbWriteStart1, load<uint32_t>(kFrameBases));
    call_game(kWriteRegister, kFbWriteStart2, load<uint32_t>(kFrameBases + 4));
    store<uint32_t>(kReadStart1, load<uint32_t>(kFrameBases));
    store<uint32_t>(kReadStart2, load<uint32_t>(kFrameBases + 4));
    if (custom == 1) {
        store<uint32_t>(kFieldOffset1, 0);
        store<uint32_t>(kFieldOffset2, 0);
        call_game(kWriteRegister, kFbReadStart1, load<uint32_t>(kReadStart1));
        call_game(kWriteRegister, kFbReadStart2, load<uint32_t>(kReadStart2));
    } else {
        call_game(kWriteRegister, kFbReadStart1, load<uint32_t>(kReadStart1));
        call_game(kWriteRegister, kFbReadStart2, load<uint32_t>(kReadStart1));
    }
    store<uint32_t>(kPendingVideo, 1);
    store<uint32_t>(kTargetWordCopy, load<uint32_t>(frame[0]));
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04B8F6, ta_bind_render_targets, game::gfx::ta_bind_render_targets)
VS2_GAME_FUNCTION(0x0C051300, ta_reinitialise, game::gfx::ta_reinitialise)
