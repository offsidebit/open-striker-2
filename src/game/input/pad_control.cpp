// Per-frame controller supervision during a match (pad_ctrl_step): watches both ports for a pulled or
// re-inserted controller and for Start, and opens / runs / closes the setting panel of hud/setting_panel.cpp.
// Everything is kept in the flags halfword of the HUD block at 0C2D8198 + 0x118:
//   0x02 / 0x04  panel opened from port 0 / port 1     0x10 / 0x20  port 0 / port 1 without a usable device
//   0x40         the panel edits the switch (see setting_panel.cpp); 0xC0 is the panel's own state
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kHud = 0x0C2D8198;
constexpr uint32_t kFlags = kHud + 0x118;    // u16, bits above
constexpr uint32_t kLevel = kHud + 0x11A;    // u8: the panel's level / cursor
constexpr uint32_t kCounter = kHud + 0x11B;  // u8: frames the panel has been up, saturating at 100
constexpr uint16_t kOpenedBy0 = 0x02, kOpenedBy1 = 0x04;
constexpr uint16_t kNoDevice0 = 0x10, kNoDevice1 = 0x20, kNoDevice = kNoDevice0 | kNoDevice1;
constexpr uint16_t kEditSwitch = 0x40;
constexpr uint16_t kTriggerBit = 0x08;       // set while the disc device reports its state (see below)
constexpr uint16_t kKeepAcrossOpen = 0xFF3F; // opening clears the panel state bits 0x40/0x80
constexpr uint8_t kCounterLimit = 100;

// Context (r14) words and the match state record it points to.
constexpr uint32_t kCtxState = 52;           // word: match state record
constexpr uint32_t kCtxPlayers = 12;         // word: record with the per-port "human" bytes +60 / +96
constexpr uint32_t kCtxPort0Owner = 92, kCtxPort1Owner = 96;  // word: address of a word (1 = owner flag)
constexpr uint32_t kCtxPadHeld = 60, kCtxPadPressed = 68;     // words: button masks (port 1 in bits 16..)
constexpr uint32_t kPlayersByteOwner0 = 60, kPlayersByteOwner1 = 96;  // bytes of the kCtxPlayers record
constexpr uint32_t kStateScene = 4, kStateActive = 76, kStateSub = 10, kStatePhase = 16, kStateMode = 8;
constexpr int16_t kSceneMatch = 3, kSubPlaying = 2, kModeBothPorts = 8, kPhaseTrigger = 11;
constexpr int32_t kActive = 1;
constexpr int16_t kFirstPlayPhase = 1, kLastPlayPhase = 9;

constexpr uint32_t kDeviceStateByte = 0x0C345FA7;  // nonzero: the disc device reports a state change
constexpr uint32_t kTriggerCheck = 0x0C120454;     // sub_0c120454() -> nonzero to drop the trigger bit
constexpr uint32_t kTriggerLatch = 0x0C349F18;     // byte set to 1 when the check says so

// Port records (pad_port_get): device word +0, buttons +12 (bit 3 = Start).
constexpr uint32_t kPadPortGet = 0x0C1233B4;
constexpr uint32_t kDeviceStandard = 0x000F06FE, kDeviceOther = 2047;  // device words of a usable controller
constexpr uint32_t kPortButtons = 12;
constexpr uint32_t kButtonStart = 0x8;

constexpr uint32_t kPanelOwnerRecord = 0x0C2E2060;  // word: record whose words +12 / +16 get 900 when opening
constexpr uint32_t kPanelOwnerTimer = 900;

constexpr uint32_t kSoundReset = 0x0C115F9A;   // snd_cmd_reset_main()
constexpr uint32_t kPlaySe = 0x0C11603E;       // snd_play_se_command_2(effect)
constexpr uint32_t kSeOpen = 297, kSeClose = 290;
constexpr uint32_t kSaveUpdateRecord = 0x0C1117F2;  // save_update_record(port)
constexpr uint32_t kPanelInput = 0x0C11368C;   // hud_setting_panel_input(port) -> nonzero while it stays up
constexpr uint32_t kPanelDraw = 0x0C1137E4;    // hud_setting_panel_draw()
constexpr uint32_t kOverlayUpdate = 0x0C11397E;  // hud_overlay_update()
constexpr uint32_t kNoDeviceStep = 0x0C114058;   // sub_0c114058(): the step while a port has no device
constexpr uint32_t kPanelFrame = 0x0C1133CC;   // hud_draw_setting_panel_frame()

// Pad masks that close the panel (pressed) unless one of the held masks is down.
constexpr uint32_t kOverlayPressed0 = 0x4, kOverlayHeldBlock0 = 1795;
constexpr uint32_t kClosePressed0 = 0x2, kCloseHeldBlock0 = 1797;
constexpr uint32_t kOverlayPressed1 = 0x40000, kOverlayHeldBlock1 = 0x07030000;
constexpr uint32_t kClosePressed1 = 0x20000, kCloseHeldBlock1 = 0x07050000;

uint16_t flags() { return load<uint16_t>(kFlags); }
void set_flags(uint32_t value) { store<uint16_t>(kFlags, static_cast<uint16_t>(value)); }

// One port's view of the context.
struct Port {
    uint32_t index;
    uint32_t owner_word;    // kCtxPort0Owner / kCtxPort1Owner
    uint16_t no_device;     // kNoDevice0 / kNoDevice1
    uint16_t other_no_device;
    uint16_t opened_by;     // kOpenedBy0 / kOpenedBy1
};

class Step {
public:
    explicit Step(uint32_t context) : context_(context) {}

    void run();

private:
    uint32_t state() const { return load<uint32_t>(context_ + kCtxState); }
    bool both_ports_mode() const { return load<int16_t>(state() + kStateMode) == kModeBothPorts; }
    bool in_play() const;
    bool port_watched(const Port& port) const;
    void watch_port(const Port& port, bool& pulled_now, bool& start_pressed);
    void open_from(const Port& port, bool start_pressed);

    // Plays the open cue (resetting the sound first) when no flag was set yet.
    void open_cue_if_idle() const {
        if (flags() == 0) {
            store<uint8_t>(kCounter, 0);
            call_game<void>(kSoundReset);
            call_game<void>(kPlaySe, kSeOpen);
        }
    }

    uint32_t context_;
};

bool Step::in_play() const {
    const uint32_t record = state();
    return load<int16_t>(record + kStateScene) == kSceneMatch && load<int32_t>(record + kStateActive) == kActive &&
           load<int16_t>(record + kStateSub) == kSubPlaying;
}

// A port is watched in the both-ports mode, or when its owner word is 0 and the players record's byte +60 is 1,
// or when the owner word is 1 and its byte +96 is 1 (the same two bytes for both ports).
bool Step::port_watched(const Port& port) const {
    if (both_ports_mode()) return true;
    const auto players_byte = [&](uint32_t offset) {
        return load<uint8_t>(load<uint32_t>(context_ + kCtxPlayers) + offset);
    };
    if (load<uint32_t>(load<uint32_t>(context_ + port.owner_word)) == 0 && players_byte(kPlayersByteOwner0) == 1) {
        return true;
    }
    if (load<uint32_t>(load<uint32_t>(context_ + port.owner_word)) != 1) return false;
    return players_byte(kPlayersByteOwner1) == 1;
}

void Step::watch_port(const Port& port, bool& pulled_now, bool& start_pressed) {
    if (!port_watched(port)) return;
    const uint32_t pad = call_game<uint32_t>(kPadPortGet, port.index);
    const uint32_t device = load<uint32_t>(pad);
    if (device != kDeviceStandard && device != kDeviceOther) {
        // No usable controller in the port.
        if (both_ports_mode()) {
            if ((flags() & port.no_device) == 0) pulled_now = true;
            set_flags(flags() | port.no_device);
            return;
        }
        if ((flags() & kNoDevice) != 0) return;
        open_cue_if_idle();
        set_flags(flags() | port.no_device);
        set_flags(flags() & kKeepAcrossOpen);
        return;
    }
    if ((flags() & port.no_device) != 0) {
        // The controller is back.
        set_flags(flags() & (kKeepAcrossOpen & ~port.no_device));
        store<uint8_t>(kLevel, 0);
        call_game<void>(kSaveUpdateRecord, port.index);
        return;
    }
    if ((flags() & port.other_no_device) != 0) return;
    if ((load<uint32_t>(pad + kPortButtons) & kButtonStart) != 0) start_pressed = true;
}

// Start on `port` opens the panel for it (or, already open, closes it again).
void Step::open_from(const Port& port, bool start_pressed) {
    if (!start_pressed) return;
    if ((flags() & port.opened_by) != 0) {
        set_flags(flags() & (kKeepAcrossOpen & ~port.opened_by));
        store<uint8_t>(kLevel, 0);
        if (load<uint32_t>(kPanelOwnerRecord) != 0) {
            store<uint32_t>(load<uint32_t>(kPanelOwnerRecord) + 12, kPanelOwnerTimer);
            store<uint32_t>(load<uint32_t>(kPanelOwnerRecord) + 16, kPanelOwnerTimer);
        }
        call_game<void>(kPlaySe, kSeOpen);
        return;
    }
    if (flags() != 0) return;
    open_cue_if_idle();
    set_flags(flags() | port.opened_by);
    set_flags(flags() & kKeepAcrossOpen);
}

void Step::run() {
    constexpr uint16_t kStateBitsCleared = 0xFFC9;  // outside play: drop the open (0x02/0x04) and no-device bits
    if (!in_play()) {
        set_flags(flags() & kStateBitsCleared);
        return;
    }
    const uint32_t record = state();
    if (load<int16_t>(record + kStatePhase) == kPhaseTrigger) {
        if (load<int8_t>(kDeviceStateByte) != 0) {
            set_flags(flags() | kTriggerBit);
            if (call_game<uint32_t>(kTriggerCheck) != 0) {
                set_flags(flags() & static_cast<uint16_t>(~kTriggerBit));
                store<uint8_t>(kTriggerLatch, 1);
            }
        } else {
            set_flags(flags() & static_cast<uint16_t>(~kTriggerBit));
        }
    }
    if (!in_play()) {
        set_flags(flags() & kStateBitsCleared);
        return;
    }
    const int16_t phase = load<int16_t>(state() + kStatePhase);
    if (phase < kFirstPlayPhase || phase > kLastPlayPhase) {
        set_flags(flags() & kStateBitsCleared);
        return;
    }

    const Port port0{0, kCtxPort0Owner, kNoDevice0, kNoDevice1, kOpenedBy0};
    const Port port1{1, kCtxPort1Owner, kNoDevice1, kNoDevice0, kOpenedBy1};
    bool pulled0 = false, pulled1 = false, start0 = false, start1 = false;
    if (load<uint32_t>(context_ + kCtxPlayers) != 0) {
        watch_port(port0, pulled0, start0);
        watch_port(port1, pulled1, start1);
    }
    if (both_ports_mode()) {
        if (pulled0 && pulled1) {
            set_flags(flags() & kKeepAcrossOpen);
            store<uint8_t>(kCounter, 0);
            call_game<void>(kSoundReset);
            call_game<void>(kPlaySe, kSeOpen);
        }
        // The no-device bits only stay while both ports lack a controller.
        const uint16_t current = flags();
        if ((current & kNoDevice0) == 0 || (current & kNoDevice1) == 0) {
            set_flags(flags() & static_cast<uint16_t>(~kNoDevice));
        }
    }
    open_from(port0, start0);
    open_from(port1, start1);

    if (flags() == 0) return;
    bool panel_up = true;
    if ((flags() & kNoDevice) != 0) {
        call_game<void>(kNoDeviceStep);
    } else if ((flags() & kOpenedBy0) != 0 || (flags() & kOpenedBy1) != 0) {
        const bool by0 = (flags() & kOpenedBy0) != 0;
        panel_up = call_game<uint32_t>(kPanelInput, by0 ? 0u : 1u) != 0;
        if (panel_up) call_game<void>(kPanelDraw);
        const uint32_t overlay_pressed = by0 ? kOverlayPressed0 : kOverlayPressed1;
        const uint32_t overlay_block = by0 ? kOverlayHeldBlock0 : kOverlayHeldBlock1;
        const uint32_t close_pressed = by0 ? kClosePressed0 : kClosePressed1;
        const uint32_t close_block = by0 ? kCloseHeldBlock0 : kCloseHeldBlock1;
        if ((load<uint32_t>(context_ + kCtxPadPressed) & overlay_pressed) != 0 &&
            (load<uint32_t>(context_ + kCtxPadHeld) & overlay_block) == 0) {
            call_game<void>(kOverlayUpdate);
        }
        if ((load<uint32_t>(context_ + kCtxPadPressed) & close_pressed) != 0 &&
            (load<uint32_t>(context_ + kCtxPadHeld) & close_block) == 0) {
            // Close: unless the switch is being edited, the opening bit goes too.
            if ((flags() & kEditSwitch) == 0) {
                set_flags(flags() & static_cast<uint16_t>(~(by0 ? kOpenedBy0 : kOpenedBy1)));
            }
            set_flags(flags() & kKeepAcrossOpen);
            store<uint8_t>(kLevel, 0);
            call_game<void>(kPlaySe, kSeClose);
        }
    }
    if (panel_up) call_game<void>(kPanelFrame);
    store<uint8_t>(kCounter, static_cast<uint8_t>(load<uint8_t>(kCounter) + 1));
    if (load<uint8_t>(kCounter) > kCounterLimit) store<uint8_t>(kCounter, kCounterLimit);
}

}  // namespace

void pad_ctrl_step(ContextPointer context) {
    GuestFrame frame(44);  // six saved registers, the return address and four local words
    Step(context.address).run();
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C113B00, pad_ctrl_step, game::input::pad_ctrl_step)
