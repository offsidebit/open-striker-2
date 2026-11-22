// The fade between the steps of the memory card screens, and the request carried out under it
// (vmu_screen_transition_step).
//
// A screen asks for something by storing a request code (2 and up) in the choice byte. The fade timer then climbs
// one step per frame, drawing a curtain sprite over the screen with an alpha of timer / 20; on the frame it reaches
// 20 the request is carried out according to the calling screen (`screen`, 5..12) and the choice drops to 1, which
// makes the timer count back down to 0 (the curtain lifts) and then clears the choice. Requests the calling screen
// does not handle only lift the curtain.
//
// The requests that write the save file (VS2_DATA_CNF, 4380 bytes of the save block at 0C2DBD9C) stamp it with the
// clock, pack the settings into the block, fill or empty its two optional sections (a 2412-byte replay at +0x6C0, a
// 196-byte record at +0x102C, each led by a "present" byte), checksum it and hand it to vmu_build_file_header.
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kReadClockFields = 0x0C1222CA;   // rtc_read_fields(destination): year halfword + six bytes
constexpr uint32_t kPackSettings = 0x0C112874;      // save_pack_settings_record()
constexpr uint32_t kChecksumCompute = 0x0C11DD38;   // save_checksum_compute()
constexpr uint32_t kBuildFileHeader = 0x0C1221C0;   // vmu_build_file_header(port, data, kind, bytes; 4 stack words)
constexpr uint32_t kReadFile = 0x0C1220E0;          // engine_ta_guarded_pair(port, name) -> nonzero once started
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;   // sprite_layer_clear_flags_all()
constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C; // asset_group_release_all(group)
constexpr uint32_t kUnpackSavedReplay = 0x0C119024; // () unpacks the replay of the loaded block
constexpr uint32_t kLayerScale = 0x0C122638;        // sprite_layer_get_scale(layer) -> float
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

// Screen state.
constexpr uint32_t kFadeTimer = 0x0C349F1E;      // byte: 0 (clear) .. 20 (curtain down)
constexpr uint32_t kChoice = 0x0C349F1F;         // byte: 0 none, 1 curtain lifting, 2.. a pending request
constexpr uint32_t kCursorSlot = 0x0C349F20;     // signed byte: card slot under the cursor
constexpr uint32_t kQuestionChoice = 0x0C349F21; // byte: yes (1) / no (0) of the question
constexpr uint32_t kPhase = 0x0C349F24;          // byte: screen phase (see vmu_screen.cpp)
constexpr uint32_t kScanIndex = 0x0C349F25;      // byte: card slot being examined / written
constexpr uint32_t kReturnFlag = 0x0C349F27;     // byte set to 1 when the replay screen hands back
constexpr uint32_t kReturnTimer = 0x0C349F34;    // word cleared with it
constexpr uint32_t kSlotStatus = 0x0C349F44;     // byte: status written by the slot checks
constexpr uint32_t kFoundSlot = 0x0C349F45;      // byte: slot the file is read from
constexpr uint32_t kProbeMode = 0x0C345FA7;      // byte: sub-mode of the probe phase (see vmu_screen.cpp)
constexpr uint32_t kActiveSlot = 0x0C345FA8;     // byte: slot of the card operation in progress
constexpr uint32_t kScreenDone = 0x0C349E31;     // byte: nonzero once the screen is left
constexpr uint32_t kPanelSide = 0x0C349F2A;      // signed byte: which of the two layout records is used
constexpr uint32_t kSideAssets = 0x0C1A191C;     // byte per side: the asset group of the screen
constexpr uint32_t kReplayReadPosition = 0x0C29E124;  // s32: frame the replay player starts from

// The HUD block's flags halfword; bit 3 holds the match animation while the screens are up.
constexpr uint32_t kHudBlock = 0x0C2D8198;
constexpr uint32_t kHudFlagsOffset = 280;
constexpr uint16_t kHoldAnimation = 0x0008;
constexpr uint32_t kKeepOtherFlags = 0xFFF7;

// The save file.
constexpr uint32_t kSaveBlock = 0x0C2DBD9C;
constexpr uint32_t kSaveBlockBytes = 4380;
constexpr uint32_t kFileName = 0x0C17FD78;       // "VS2_DATA_CNF"
constexpr uint32_t kFileComment = 0x0C17FDB8;    // "VIRTUA STRIKER2  2000.1"
constexpr uint32_t kFileKind = 0;
constexpr uint32_t kIconOffset = 0;
constexpr uint32_t kReplaySection = 0x0C2DC45C;  // save block + 0x6C0: present byte, then the replay
constexpr uint32_t kReplaySource = 0x0C2DA634;
constexpr uint32_t kReplayBytes = 2412;
constexpr uint32_t kRecordSection = 0x0C2DCDC8;  // save block + 0x102C: present byte, then the record
constexpr uint32_t kRecordSource = 0x0C2DB3DC;
constexpr uint32_t kRecordBytes = 196;

// The calling screens, named after what their requests do here.
enum Screen : uint8_t {
    kScreenSave = 5,
    kScreenStart = 6,
    kScreenLeave = 7,
    kScreenLoad = 8,
    kScreenProbe = 9,
    kScreenPick = 10,
    kScreenReplay = 11,
    kScreenReplayEnd = 12,
};

// Phases and probe sub-modes this function stores (vmu_screen.cpp names those it knows by their message).
constexpr uint8_t kPhaseProbe = 0, kPhaseAfterSave = 1, kPhaseSelect = 2, kPhasePicked = 3, kPhaseReplayEnded = 4,
                  kPhaseReplay = 5, kPhaseMessage3 = 9;
constexpr uint8_t kModeCount = 0, kModeReading = 2, kModeWriting = 4, kModeIdle = 6, kModeDone = 7;

constexpr uint8_t kChoiceNone = 0, kChoiceLifting = 1, kFirstRequest = 2;
constexpr uint8_t kFadeSteps = 20;
constexpr int32_t kReplayStartFrame = 16;

// Results for the caller.
constexpr int32_t kResultNone = 0, kResultContinue = 1, kResultLeave = 3, kResultClosed = 4;

// The curtain sprite: a stretched quad from (-1, -1), its depth a fraction of sprite layer 0's scale.
constexpr uint32_t kCurtainSprite = 17856;
constexpr uint32_t kCurtainLayer = 0;
constexpr float kCurtainX = -1.0f, kCurtainY = -1.0f, kCurtainWidth = 85.0f, kCurtainHeight = 60.0f;
constexpr float kCurtainDepth = 0x1.333332p-2f;   // 0.3 as the game stores it (0x3E999999)
constexpr float kFadeDivisor = 20.0f;

// The frame of the original: six saved registers, fr15, pr and 12 bytes of locals - the HUD block's address at
// +0 (kept there and read back from there) and the clock stamp at +4.
constexpr uint32_t kFrameBytes = 44;
constexpr uint32_t kHudPointerSlot = 0, kStampSlot = 4;

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

void set(uint32_t address, uint8_t value) { store<uint8_t>(address, value); }
uint8_t copy_of(uint32_t address) { return static_cast<uint8_t>(load<int8_t>(address)); }

// The address of the flags halfword, through the pointer the frame keeps.
uint32_t hud_flags_address(const GuestFrame& frame) { return load<uint32_t>(frame[kHudPointerSlot]) + kHudFlagsOffset; }
void release_animation(const GuestFrame& frame) {
    const uint32_t flags = hud_flags_address(frame);
    store<uint16_t>(flags, static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(flags)) & kKeepOtherFlags));
}
void hold_animation(const GuestFrame& frame) {
    const uint32_t flags = hud_flags_address(frame);
    store<uint16_t>(flags, static_cast<uint16_t>(load<int16_t>(flags) | kHoldAnimation));
}

enum class SaveSections { kNone, kReplay, kRecord };

// Starts writing the save file to the card under the cursor, with the given optional section. `phase` is the
// phase the screen moves to. Returns vmu_build_file_header's result (0 when the write could not be set up).
int32_t start_save(const GuestFrame& frame, uint8_t phase, SaveSections sections) {
    set(kPhase, phase);
    set(kProbeMode, kModeWriting);
    set(kActiveSlot, copy_of(kCursorSlot));
    set(kScanIndex, copy_of(kCursorSlot));
    call_game(kReadClockFields, frame[kStampSlot]);
    call_game(kPackSettings);
    switch (sections) {
        case SaveSections::kNone:
            set(kReplaySection, 0);
            set(kRecordSection, 0);
            break;
        case SaveSections::kReplay:
            copy_words_unrolled(kReplaySection, kReplaySource, kReplayBytes);
            set(kReplaySection, 1);
            set(kRecordSection, 0);
            break;
        case SaveSections::kRecord:
            set(kReplaySection, 0);
            copy_bytes(kRecordSection, kRecordSource, kRecordBytes);
            set(kRecordSection, 1);
            break;
    }
    call_game(kChecksumCompute);
    const PushedWords pushed{kIconOffset, frame[kStampSlot], kFileName, kFileComment};
    return call_game<int32_t>(kBuildFileHeader, static_cast<uint32_t>(load<uint8_t>(kScanIndex)), kSaveBlock, kFileKind,
                              kSaveBlockBytes);
}

// A save started (nonzero `result`) moves the probe on to its "done" message.
void finish_save_start(int32_t result, uint8_t phase) {
    if (result == 0) return;
    set(kPhase, phase);
    set(kProbeMode, kModeDone);
}

// The requests of each screen; each returns the result for the caller.
int32_t save_request(const GuestFrame& frame, uint8_t choice) {
    if (choice == 5) {
        set(kQuestionChoice, 0);
        set(kPhase, kPhaseAfterSave);
        set(kProbeMode, kModeIdle);
        return kResultNone;
    }
    SaveSections sections;
    if (choice == 9) {
        sections = SaveSections::kNone;
    } else if (choice == 10) {
        sections = SaveSections::kReplay;
    } else if (choice == 11) {
        sections = SaveSections::kRecord;
    } else {
        return kResultNone;
    }
    const int32_t result = start_save(frame, kPhaseAfterSave, sections);
    finish_save_start(result, kPhaseAfterSave);
    return result;
}

int32_t start_request(uint8_t choice) {
    switch (choice) {
        case 9:
            set(kPhase, kPhaseAfterSave);
            set(kQuestionChoice, 0);
            set(kProbeMode, kModeIdle);
            return kResultNone;
        case 10:
        case 11: call_game(kClearLayerFlags); return kResultClosed;
        case 12:
            set(kPhase, kPhaseProbe);
            set(kProbeMode, kModeCount);
            return kResultNone;
        case 13:
        case 14:
            set(kPhase, kPhaseProbe);
            set(kProbeMode, kModeCount);
            return kResultLeave;
        case 15:
            set(kPhase, kPhaseSelect);
            set(kScanIndex, copy_of(kSlotStatus));
            return kResultNone;
        default: set(kProbeMode, kModeCount); return kResultContinue;
    }
}

int32_t leave_request(uint8_t choice) {
    if (choice != 7) return kResultNone;
    call_game(kClearLayerFlags);
    const uint8_t side = load<uint8_t>(kPanelSide);
    call_game(kReleaseAssetGroup, static_cast<uint32_t>(load<uint8_t>(kSideAssets + side)));
    return kResultContinue;
}

// Closes the screens: clears the layer flags and marks the screen as left.
int32_t close_screens() {
    call_game(kClearLayerFlags);
    set(kScreenDone, 1);
    return kResultLeave;
}

int32_t load_request(const GuestFrame& frame, uint8_t choice) {
    switch (choice) {
        case 3: {
            set(kPhase, kPhaseProbe);
            set(kProbeMode, kModeReading);
            set(kFoundSlot, copy_of(kCursorSlot));
            set(kActiveSlot, copy_of(kFoundSlot));
            const uint32_t slot = load<uint8_t>(kFoundSlot);
            if (call_game<uint32_t>(kReadFile, slot, kFileName) != 0) set(kProbeMode, kModeDone);
            return kResultNone;
        }
        case 4: {
            const int32_t result = start_save(frame, kPhaseProbe, SaveSections::kNone);
            finish_save_start(result, kPhaseProbe);
            return result;
        }
        case 5:
            set(kPhase, kPhaseProbe);
            set(kProbeMode, kModeDone);
            return kResultNone;
        case 6:
            set(kPhase, kPhaseMessage3);
            set(kProbeMode, kModeIdle);
            return kResultNone;
        case 8: return close_screens();
        default:
            set(kQuestionChoice, 0);
            set(kPhase, kPhaseProbe);
            set(kProbeMode, kModeIdle);
            return kResultNone;
    }
}

int32_t probe_request(uint8_t choice) {
    if (choice == 2) {
        set(kPhase, kPhaseSelect);
        return kResultNone;
    }
    if (choice == 5) {
        set(kPhase, kPhaseMessage3);
        return kResultNone;
    }
    return close_screens();
}

int32_t pick_request(const GuestFrame& frame, uint8_t choice) {
    if (choice == 2) {
        set(kPhase, kPhasePicked);
        set(kScanIndex, copy_of(kCursorSlot));
        return kResultNone;
    }
    set(kProbeMode, kModeCount);
    release_animation(frame);
    return kResultLeave;
}

int32_t replay_request(const GuestFrame& frame, uint8_t choice) {
    if (choice != 2) {
        set(kProbeMode, kModeCount);
        set(kPhase, kPhaseProbe);
        return kResultNone;
    }
    call_game(kUnpackSavedReplay);
    set(kPhase, kPhaseReplay);
    release_animation(frame);
    store<int32_t>(kReplayReadPosition, kReplayStartFrame);
    return kResultContinue;
}

int32_t replay_end_request(const GuestFrame& frame, uint8_t choice) {
    if (choice != 7) return kResultNone;
    hold_animation(frame);
    set(kPhase, kPhaseReplayEnded);
    set(kReturnFlag, 1);
    store<uint32_t>(kReturnTimer, 0);
    return kResultNone;
}

int32_t carry_out_request(const GuestFrame& frame, uint8_t screen, uint8_t choice) {
    switch (screen) {
        case kScreenSave: return save_request(frame, choice);
        case kScreenStart: return start_request(choice);
        case kScreenLeave: return leave_request(choice);
        case kScreenLoad: return load_request(frame, choice);
        case kScreenProbe: return probe_request(choice);
        case kScreenPick: return pick_request(frame, choice);
        case kScreenReplay: return replay_request(frame, choice);
        case kScreenReplayEnd: return replay_end_request(frame, choice);
        default: return kResultNone;
    }
}

}  // namespace

// One frame of the curtain for screen `screen` (its low byte): lifts it while the choice is 1, lowers it while a
// request is pending and carries the request out once it is fully down, then draws it. Returns what the request
// asks of the caller: 0 nothing, 1 continue, 3 leave, 4 the screens closed, or vmu_build_file_header's result for
// a save that was started.
int32_t vmu_screen_transition_step(uint32_t screen) {
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kHudPointerSlot], kHudBlock);
    int32_t result = kResultNone;

    if (load<uint8_t>(kFadeTimer) > 0 && load<uint8_t>(kChoice) == kChoiceLifting) {
        const uint8_t timer = static_cast<uint8_t>(load<int8_t>(kFadeTimer) - 1);
        set(kFadeTimer, timer);
        if (timer == 0) set(kChoice, kChoiceNone);
    }
    if (load<uint8_t>(kFadeTimer) < kFadeSteps && load<uint8_t>(kChoice) >= kFirstRequest) {
        const uint8_t timer = static_cast<uint8_t>(load<int8_t>(kFadeTimer) + 1);
        set(kFadeTimer, timer);
        if (timer == kFadeSteps) {
            const uint8_t choice = load<uint8_t>(kChoice);
            result = carry_out_request(frame, static_cast<uint8_t>(screen), choice);
            set(kChoice, kChoiceLifting);
        }
    }

    const float alpha = static_cast<float>(static_cast<int32_t>(load<uint8_t>(kFadeTimer))) / kFadeDivisor;
    float scale;
    {
        const PushedWords saved{float_bits(alpha)};   // the original keeps the alpha on the stack over this call
        scale = call_game<float>(kLayerScale, kCurtainLayer);
    }
    call_game(kDrawSpriteAlpha, kCurtainSprite, kCurtainX, kCurtainY, kCurtainWidth, kCurtainHeight,
              scale * kCurtainDepth, alpha);
    return result;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11DDEC, vmu_screen_transition_step, game::save::vmu_screen_transition_step)
