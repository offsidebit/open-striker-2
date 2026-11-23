// The memory card screen, one frame at a time (vmu_screen_step). The screen phase byte selects what the frame
// does: probing the cards (and loading the settings from the file found), choosing a slot, a yes / no question,
// and the last messages, while vmu_screen_transition_step runs every frame. Messages are shown with vmu_draw_panel, which
// returns the answer once its fade has run (1..3), 4 while it is busy and 0 while idle; storing an answer and a fade
// timer of 10 into the panel closes it.
//
// Buttons are tested with input_button_4_free / input_button_2_free (A and B of either port); the context word +68
// holds the buttons pressed this frame (both ports: port 1 in the upper half).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;    // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;    // sprite_layer_clear_flags_all()
constexpr uint32_t kDrawTileGrid = 0x0C0ED1B6;       // hud_draw_tile_grid(depth)
constexpr uint32_t kSaveFlowStep = 0x0C11DDEC;       // vmu_screen_transition_step(mode) -> status
constexpr uint32_t kCountPresent = 0x0C11D830;       // vmu_count_present(name, blocks, &status) -> count
constexpr uint32_t kDrawPanel = 0x0C11B3D0;          // vmu_draw_panel(message, slot) -> answer / 4 busy / 0
constexpr uint32_t kSlotReady = 0x0C022A12;          // (slot) -> nonzero when the slot's device answers
constexpr uint32_t kFileIsOpen = 0x0C1222A4;         // file_is_open(slot)
constexpr uint32_t kFileOpen = 0x0C122104;           // file_open_handle(slot, destination, name)
constexpr uint32_t kChecksumVerify = 0x0C11DD78;     // save_checksum_verify() -> nonzero when the block is valid
constexpr uint32_t kUnpackSettings = 0x0C112CA6;     // save_unpack_settings_record()
constexpr uint32_t kPackOptionFlags = 0x0C119102;    // option_pack_flags()
constexpr uint32_t kButtonA = 0x0C1157E0;            // input_button_4_free(port selector) -> nonzero when pressed
constexpr uint32_t kButtonB = 0x0C115842;            // input_button_2_free(port selector)
constexpr uint32_t kPlaySe = 0x0C11603E;             // snd_play_se_command_2(effect)
constexpr uint32_t kUpdatePresentBits = 0x0C11D912;  // vmu_update_present_bits()
constexpr uint32_t kUpdateFlags = 0x0C11D996;        // vmu_mark_config_file_slots()
constexpr uint32_t kSlotSelectUpdate = 0x0C11C4F2;   // vmu_slot_select_update(mode)
constexpr uint32_t kGetSlotStatus = 0x0C11D764;      // vmu_get_slot_status(name, slot, &status, 0, blocks)
constexpr uint32_t kGetSlotRecord = 0x0C121F86;      // vmu_get_slot_record(slot) -> record

// Screen state.
constexpr uint32_t kFrameCounter = 0x0C349F38;  // word: frames since the screen opened
constexpr uint32_t kScreenDone = 0x0C349E31;    // byte: nonzero once the screen has timed out
constexpr uint32_t kPhase = 0x0C349F24;         // byte: screen phase (Phase)
constexpr uint32_t kProbeMode = 0x0C345FA7;     // byte: sub-mode of the probe phase, also set by the others
constexpr uint32_t kChoice = 0x0C349F1F;        // byte: the choice made on the screen (3, 4, 6, 7, 8); 0 while none
constexpr uint32_t kMessageSlot = 0x0C349F16;   // byte: slot named by the messages
constexpr uint32_t kScanIndex = 0x0C349F25;     // byte: slot being examined
constexpr uint32_t kFoundSlot = 0x0C349F45;     // byte: slot read by the message-9 question and the file load
constexpr uint32_t kCursorSlot = 0x0C349F20;    // signed byte: slot under the cursor, >= 8 none
constexpr uint32_t kSlotStatus = 0x0C349F44;    // byte: status written by the slot checks (0 = usable)
constexpr uint32_t kPresentCount = 0x0C349F23;  // byte: number of cards found
constexpr uint32_t kPanelAnswer = 0x0C349F19;   // byte: the message panel's state (an answer closes it)
constexpr uint32_t kPanelTimer = 0x0C349F1A;    // byte: the message panel's fade timer
constexpr uint32_t kBuildStatus = 0x0C349F1B;   // byte: status of the last block build
constexpr uint32_t kQuestionChoice = 0x0C349F21;  // byte: yes (1) / no (0) of the question (message 1)
constexpr uint32_t kFileName = 0x0C17FD78;      // "VS2_DATA_CNF"
constexpr uint32_t kSaveBlock = 0x0C2DBD9C;     // the save data block

// Phases and probe sub-modes, named after the message they show where their meaning is not known.
enum Phase : uint8_t {
    kProbe = 0,
    kSelect = 2,
    kPhaseMessage4 = 6,
    kPhaseMessage5 = 7,
    kPhaseMessage3 = 9,
    kQuestion = 10,
    kPhaseMessage21 = 11,
};
enum ProbeMode : uint8_t {
    kModeCount = 0,
    kModeIdle = 6,
    kModeMessage10 = 4,
    kModeMessage9 = 2,
    kModeMessage2 = 7,
    kModeMessage13 = 9,
    kModeMessage12 = 8,
    kModeClosing = 12,
};

constexpr int32_t kResultTimedOut = 3;
constexpr uint32_t kTimeOutFrames = 2000;
constexpr uint32_t kRequiredBlocks = 12;     // blocks the file needs (the free-block test of the question)
constexpr uint32_t kEitherPort = 2;
constexpr uint32_t kCtxPadPressed = 68;
constexpr uint32_t kPressedRight = 0x00800080, kPressedLeft = 0x00400040, kPressedStart = 0x00080008;
constexpr uint32_t kSeConfirm = 289, kSeCancel = 290, kSeCursor = 292;
constexpr uint32_t kRecordFreeBlocks = 58;       // u16 of the slot record
constexpr uint8_t kPanelClosing = 10;            // fade timer stored with an answer
constexpr uint32_t kSlotCount = 8;
constexpr float kTileGridDepth = 0x1.0624DCp-9f;  // 0.002 as the game stores it (0x3B03126E)

// The frame of the original: six saved registers, pr and 12 bytes of locals.
constexpr uint32_t kFrameBytes = 40;

uint8_t byte(uint32_t address) { return load<uint8_t>(address); }
int8_t signed_byte(uint32_t address) { return load<int8_t>(address); }
void set(uint32_t address, uint8_t value) { store<uint8_t>(address, value); }

uint32_t slot_argument(uint32_t address) { return static_cast<uint32_t>(load<int8_t>(address)); }
int32_t draw_panel(uint32_t message, uint32_t slot) { return call_game<int32_t>(kDrawPanel, message, slot); }
bool pressed_a() { return call_game<int32_t>(kButtonA, kEitherPort) != 0; }
bool pressed_b() { return call_game<int32_t>(kButtonB, kEitherPort) != 0; }
void play(uint32_t effect) { call_game(kPlaySe, effect); }
bool pressed(ContextPointer ctx, uint32_t mask) { return (load<uint32_t>(ctx.address + kCtxPadPressed) & mask) != 0; }

// Closes the message panel with `answer`.
void answer_panel(uint8_t answer) {
    set(kPanelAnswer, answer);
    set(kPanelTimer, kPanelClosing);
}

void refresh_slots() {
    call_game(kUpdatePresentBits);
    call_game(kUpdateFlags);
    call_game(kSlotSelectUpdate, 0u);
}

// A notice of the probe phase: A or B returns to the idle probe, with the sound of the button B state.
void probe_notice(uint32_t message, uint32_t slot) {
    draw_panel(message, slot);
    if (!pressed_a() && !pressed_b()) return;
    set(kPhase, kProbe);
    set(kProbeMode, kModeIdle);
    play(pressed_b() ? kSeCancel : kSeConfirm);
}

void probe_phase() {
    call_game<int32_t>(kSaveFlowStep, 9u);
    switch (byte(kProbeMode)) {
        case kModeCount:
        case kModeIdle:
            set(kProbeMode, kModeIdle);
            set(kPresentCount,
                static_cast<uint8_t>(call_game<int32_t>(kCountPresent, kFileName, kRequiredBlocks, kSlotStatus)));
            if (signed_byte(kChoice) == 0) set(kPhase, kPhaseMessage3);
            return;
        case kModeMessage10: {
            const int32_t answer = draw_panel(10, slot_argument(kMessageSlot));
            if (answer == 1) {
                set(kMessageSlot, byte(kScanIndex));
                set(kPhase, kPhaseMessage5);
                set(kProbeMode, kModeCount);
            } else if (answer == 2) {
                set(kProbeMode, kModeMessage13);
            } else if (answer == 0) {
                if (call_game<int32_t>(kSlotReady, static_cast<uint32_t>(byte(kScanIndex))) == 0) {
                    answer_panel(2);
                } else if (call_game<int32_t>(kFileIsOpen, static_cast<uint32_t>(byte(kScanIndex))) != 0) {
                    answer_panel(1);
                }
            }
            return;
        }
        case kModeMessage9: {
            const int32_t answer = draw_panel(9, slot_argument(kMessageSlot));
            if (answer == 1) {
                set(kMessageSlot, byte(kFoundSlot));
                call_game(kUnpackSettings);
                call_game(kPackOptionFlags);
                set(kPhase, kPhaseMessage4);
                set(kProbeMode, kModeCount);
            } else if (answer == 2) {
                set(kProbeMode, kModeMessage12);
            } else if (answer == 0) {
                const uint32_t slot = byte(kFoundSlot);
                if (call_game<int32_t>(kSlotReady, slot) == 0) {
                    answer_panel(2);
                } else if (call_game<int32_t>(kFileOpen, static_cast<uint32_t>(byte(kFoundSlot)), kSaveBlock,
                                              kFileName) != 0) {
                    if (call_game<int32_t>(kChecksumVerify) != 0 && signed_byte(kBuildStatus) == 0) {
                        answer_panel(1);
                    } else {
                        set(kPhase, kPhaseMessage21);
                    }
                }
            }
            call_game<int32_t>(kSaveFlowStep, 9u);
            return;
        }
        case kModeMessage2: probe_notice(2, slot_argument(kMessageSlot)); return;
        case kModeMessage13: probe_notice(13, slot_argument(kScanIndex)); return;
        case kModeMessage12: probe_notice(12, slot_argument(kFoundSlot)); return;
        default: return;
    }
}

// Slot choice: A checks the slot under the cursor with vmu_get_slot_status (a real slot goes to the question when
// the check fails and is marked pending otherwise; with no slot under the cursor a passed check leads to message 3),
// B marks the choice pending (8).
void select_phase() {
    refresh_slots();
    if (signed_byte(kChoice) == 0) {
        if (pressed_a()) {
            {
                const PushedWords blocks{kRequiredBlocks};
                call_game<int32_t>(kGetSlotStatus, kFileName, slot_argument(kCursorSlot), kSlotStatus, 0u);
            }
            if (signed_byte(kCursorSlot) < static_cast<int8_t>(kSlotCount)) {
                if (byte(kSlotStatus) == 0)
                    set(kChoice, 3);
                else
                    set(kPhase, kQuestion);
            } else if (byte(kSlotStatus) == 0) {
                set(kPhase, kPhaseMessage3);
                set(kProbeMode, kModeIdle);
            } else {
                set(kChoice, 8);
            }
            play(kSeConfirm);
        } else if (pressed_b()) {
            set(kChoice, 8);
            play(kSeCancel);
        }
    }
    call_game<int32_t>(kSaveFlowStep, 8u);
}

// The question about the slot under the cursor: left / right move between yes (1) and no (0); A answers (pending 4
// for yes when the card has the blocks free, 6 otherwise), B answers 6.
void question_phase(ContextPointer ctx) {
    draw_panel(1, slot_argument(kMessageSlot));
    set(kProbeMode, kModeIdle);
    const uint32_t record = call_game<uint32_t>(kGetSlotRecord, slot_argument(kCursorSlot));
    if (pressed(ctx, kPressedRight)) {
        if (signed_byte(kQuestionChoice) != 0) play(kSeCursor);
        set(kQuestionChoice, 0);
    }
    if (pressed(ctx, kPressedLeft)) {
        if (signed_byte(kQuestionChoice) == 0) play(kSeCursor);
        set(kQuestionChoice, 1);
    }
    if (signed_byte(kChoice) == 0 && pressed_a()) {
        const bool yes =
            signed_byte(kQuestionChoice) != 0 && load<uint16_t>(record + kRecordFreeBlocks) >= kRequiredBlocks;
        set(kChoice, yes ? 4 : 6);
        play(kSeConfirm);
    } else if (signed_byte(kChoice) == 0 && pressed_b()) {
        set(kChoice, 6);
        play(kSeCancel);
    }
    call_game<int32_t>(kSaveFlowStep, 8u);
}

// Message 3: A or B closes it with answer 1, which returns to the slot choice; untouched for 2000 frames since the
// screen opened, it ends the screen.
int32_t message3_phase(int32_t result) {
    const int32_t answer = draw_panel(3, slot_argument(kMessageSlot));
    if (answer == 1) {
        set(kPhase, kSelect);
    } else if (answer == 0) {
        if (signed_byte(kChoice) == 0 && (pressed_a() || pressed_b())) {
            answer_panel(1);
            play(pressed_b() ? kSeCancel : kSeConfirm);
        } else if (load<uint32_t>(kFrameCounter) > kTimeOutFrames) {
            call_game(kClearLayerFlags);
            result = kResultTimedOut;
            set(kScreenDone, 1);
        }
    }
    call_game<int32_t>(kSaveFlowStep, 9u);
    refresh_slots();
    return result;
}

// The last messages (4, 5, 21): A, B (or Start where `startCloses`) marks them pending (7) once; the save flow's
// status is the frame's result.
int32_t closing_phase(uint8_t mode, uint32_t message, bool startCloses, ContextPointer ctx) {
    set(kProbeMode, mode);
    draw_panel(message, slot_argument(kMessageSlot));
    if (signed_byte(kChoice) == 0 && (pressed_a() || pressed_b() || (startCloses && pressed(ctx, kPressedStart)))) {
        set(kChoice, 7);
        play(pressed_b() ? kSeCancel : kSeConfirm);
    }
    return call_game<int32_t>(kSaveFlowStep, 9u);
}

}  // namespace

// vmu_screen_step @0C11E2D6: returns 3 once the screen has timed out, the save flow's status in the closing phases
// and 0 otherwise.
int32_t vmu_screen_step(ContextPointer ctx) {
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    if (signed_byte(kScreenDone) != 0) return kResultTimedOut;

    call_game(kClearLayerFlag0, 1u);
    if (signed_byte(kPhase) != 0 || (signed_byte(kProbeMode) != 0 && byte(kProbeMode) != kModeIdle)) {
        call_game(kDrawTileGrid, kTileGridDepth);
    }
    switch (byte(kPhase)) {
        case kProbe: probe_phase(); return 0;
        case kSelect: select_phase(); return 0;
        case kQuestion: question_phase(ctx); return 0;
        case kPhaseMessage3: return message3_phase(0);
        case kPhaseMessage4: return closing_phase(kModeClosing, 4, true, ctx);
        case kPhaseMessage5: return closing_phase(kModeClosing, 5, true, ctx);
        case kPhaseMessage21: return closing_phase(kModeMessage2, 21, false, ctx);
        default: return 0;
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11E2D6, vmu_screen_step, game::save::vmu_screen_step)
