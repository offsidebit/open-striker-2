// The per-frame merge of the two controller ports into the masks the game reads from its controller context (r14):
// port 0 in bits 0..15, port 1 in bits 16..31. Only the eleven buttons of mask 0x7FF are taken from a port, and
// only from a port whose summary record (pad_port_get) shows a usable device. Two analog halfwords of each port
// (+26 and +24 of the summary) act as two more buttons, bit 0x1 and bit 0x100 of the port's half, "down" beyond
// 128; whether such a button was just pressed or just let go is judged against the previous frame's masks.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kPadPortGet = 0x0C1233B4;          // pad_port_get(port) -> summary record
constexpr uint32_t kCheckSoftReset = 0x0C115578;      // pad_check_soft_reset()
constexpr uint32_t kCheckDriveState = 0x0C10D9B8;     // fatal_check_drive_state()
constexpr uint32_t kMatchResetState = 0x0C115660;     // match_reset_state()
constexpr uint32_t kResetRequest = 0x0C1A0914;        // s8: 1 asks for match_reset_state

// Port summary record.
constexpr uint32_t kPortDevice = 0;                   // word: device class
constexpr uint32_t kDeviceStandard = 0x000F06FE, kDeviceOther = 2047;
constexpr uint32_t kPortPressed = 12, kPortReleased = 16, kPortHeld = 20;   // words, buttons in the low 16 bits
constexpr uint32_t kPortAnalogA = 26, kPortAnalogB = 24;                    // s16
constexpr uint32_t kButtons = 0x7FF;
constexpr int32_t kAnalogDown = 128;
constexpr uint32_t kAnalogBitA = 0x1, kAnalogBitB = 0x100;
constexpr uint32_t kPort1Shift = 16;

// Controller context words.
constexpr uint32_t kCtxHeld = 60, kCtxHeldOrReleased = 64, kCtxPressed = 68, kCtxReleased = 72;

struct Masks {
    uint32_t held = 0, pressed = 0, released = 0;
};

bool usable(uint32_t port) {
    const uint32_t device = load<uint32_t>(port + kPortDevice);
    return device == kDeviceStandard || device == kDeviceOther;
}

// One analog halfword as a button: down beyond 128 (and newly pressed when it was neither held nor pressed last
// frame), otherwise let go when it was. `releaseBit` is the bit the release is recorded in.
void analog_button(Masks& masks, int32_t value, uint32_t bit, uint32_t releaseBit, uint32_t previousHeld,
                   uint32_t previousPressed) {
    const bool wasDown = (previousHeld & bit) != 0 || (previousPressed & bit) != 0;
    if (value > kAnalogDown) {
        if (!wasDown) masks.pressed |= bit;
        masks.held |= bit;
    } else if (wasDown) {
        masks.released |= releaseBit;
    }
}

}  // namespace

// pad_merge_port_states: builds this frame's held / pressed / released masks, stores them (and held | released) in
// the controller context, then runs the soft-reset and drive checks and, when one asked for it, the match reset.
void merge_port_states(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 7 * 4 + 56;   // r8..r13, pr and 56 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t port0 = call_game<uint32_t>(kPadPortGet, 0u);
    const uint32_t port1 = call_game<uint32_t>(kPadPortGet, 1u);
    const uint32_t previousHeld = load<uint32_t>(context.address + kCtxHeld);
    const uint32_t previousPressed = load<uint32_t>(context.address + kCtxPressed);

    Masks masks;
    if (usable(port0)) {
        masks.held |= load<uint32_t>(port0 + kPortHeld) & kButtons;
        masks.pressed |= load<uint32_t>(port0 + kPortPressed) & kButtons;
        masks.released |= load<uint32_t>(port0 + kPortReleased) & kButtons;
        analog_button(masks, load<int16_t>(port0 + kPortAnalogA), kAnalogBitA, kAnalogBitA, previousHeld,
                      previousPressed);
        analog_button(masks, load<int16_t>(port0 + kPortAnalogB), kAnalogBitB, kAnalogBitB, previousHeld,
                      previousPressed);
    }
    if (usable(port1)) {
        masks.held |= (load<uint32_t>(port1 + kPortHeld) & kButtons) << kPort1Shift;
        masks.pressed |= (load<uint32_t>(port1 + kPortPressed) & kButtons) << kPort1Shift;
        masks.released |= (load<uint32_t>(port1 + kPortReleased) & kButtons) << kPort1Shift;
        // The original records port 1's analog releases in port 0's bits (0x1 and 0x100) - kept as it is.
        analog_button(masks, load<int16_t>(port1 + kPortAnalogA), kAnalogBitA << kPort1Shift, kAnalogBitA, previousHeld,
                      previousPressed);
        analog_button(masks, load<int16_t>(port1 + kPortAnalogB), kAnalogBitB << kPort1Shift, kAnalogBitB, previousHeld,
                      previousPressed);
    }

    store<uint32_t>(context.address + kCtxHeld, masks.held);
    store<uint32_t>(context.address + kCtxHeldOrReleased, masks.held | masks.released);
    store<uint32_t>(context.address + kCtxPressed, masks.pressed);
    store<uint32_t>(context.address + kCtxReleased, masks.released);

    call_game(kCheckSoftReset);
    call_game(kCheckDriveState);
    if (load<int8_t>(kResetRequest) == 1) call_game(kMatchResetState);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C115020, pad_merge_port_states, game::input::merge_port_states)
