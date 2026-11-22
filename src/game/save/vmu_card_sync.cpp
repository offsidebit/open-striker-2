// The memory card check the menu scenes run before going on (vmu_card_sync_step): it looks for the save file
// (VS2_DATA_CNF) on the card in the message slot, reads it into the save block, and - when what it read differs
// from the game's current settings - merges the two and writes the file back. Messages are shown with
// vmu_draw_panel and the curtain of vmu_screen_transition_step (screen 7) runs under the notices.
//
// The step returns 0 while it runs. When it ends it stores its code in the "screen done" byte and returns 0 once
// more; the next call returns that code, resets the screen variables and starts over.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;    // asset_slot_update(group)
constexpr uint32_t kResetScreenVars = 0x0C11904C;    // match_reset_vars(keep message slot)
constexpr uint32_t kDrawTileGrid = 0x0C0ED1B6;       // hud_draw_tile_grid(depth)
constexpr uint32_t kGetSlotStatus = 0x0C11D764;      // vmu_get_slot_status(name, slot, &status, 0, blocks)
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;    // sprite_layer_clear_flags_all()
constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C;  // asset_group_release_all(group)
constexpr uint32_t kResetBanners = 0x0C09A9AA;       // hud_reset_banners(), on the context
constexpr uint32_t kPackSettings = 0x0C112874;       // save_pack_settings_record()
constexpr uint32_t kChecksumCompute = 0x0C11DD38;    // save_checksum_compute() -> checksum
constexpr uint32_t kChecksumVerify = 0x0C11DD78;     // save_checksum_verify() -> nonzero when the block is valid
constexpr uint32_t kChecksumMatches = 0x0C11DD9E;    // save_check_valid() -> nonzero when unchanged since loading
constexpr uint32_t kReadFile = 0x0C1220E0;           // engine_ta_guarded_pair(slot, name) -> nonzero once started
constexpr uint32_t kSlotReady = 0x0C022A12;          // (slot) -> nonzero when the slot's device answers
constexpr uint32_t kFileOpen = 0x0C122104;           // file_open_handle(slot, destination, name)
constexpr uint32_t kFileIsOpen = 0x0C1222A4;         // file_is_open(slot)
constexpr uint32_t kGetEngineWord = 0x0C1230DA;      // asset_wait_mode_get()
constexpr uint32_t kSetEngineWord = 0x0C1230E0;      // asset_wait_mode_set(value)
constexpr uint32_t kReadClockFields = 0x0C1222CA;    // rtc_read_fields(destination)
constexpr uint32_t kBuildFileHeader = 0x0C1221C0;    // vmu_build_file_header(port, data, kind, bytes; 4 stack words)
constexpr uint32_t kDrawPanel = 0x0C11B3D0;          // vmu_draw_panel(message, slot) -> answer / 4 busy / 0
constexpr uint32_t kButtonA = 0x0C1157E0;            // input_button_4_free(port selector)
constexpr uint32_t kButtonB = 0x0C115842;            // input_button_2_free(port selector)
constexpr uint32_t kPlaySe = 0x0C11603E;             // snd_play_se_command_2(effect)
constexpr uint32_t kTransitionStep = 0x0C11DDEC;     // vmu_screen_transition_step(screen) -> result

// Screen state (see vmu_screen.cpp).
constexpr uint32_t kFrameCounter = 0x0C349F38;   // word: frames since the screen opened
constexpr uint32_t kScreenDone = 0x0C349E31;     // byte: the end code, nonzero once the check is over
constexpr uint32_t kPhase = 0x0C349F24;          // byte: screen phase
constexpr uint32_t kProbeMode = 0x0C345FA7;      // byte: sub-mode of the probe phase
constexpr uint32_t kActiveSlot = 0x0C345FA8;     // byte: slot of the card operation in progress
constexpr uint32_t kMessageSlot = 0x0C349F16;    // signed byte: slot named by the messages, >= 8 none
constexpr uint32_t kSlotStatus = 0x0C349F44;     // byte: status written by vmu_get_slot_status (0 = file found)
constexpr uint32_t kFoundSlot = 0x0C349F45;      // byte: slot the file is read from and written to
constexpr uint32_t kFadeTimer = 0x0C349F1E;      // byte: the curtain's timer
constexpr uint32_t kChoice = 0x0C349F1F;         // byte: 0 none, 1 curtain lifting, 2.. a pending request
constexpr uint32_t kPanelAnswer = 0x0C349F19;    // byte: the message panel's state (an answer closes it)
constexpr uint32_t kPanelTimer = 0x0C349F1A;     // byte: the message panel's fade timer
constexpr uint32_t kBuildStatus = 0x0C349F1B;    // byte: status of the last block build
constexpr uint32_t kLoadedChecksum = 0x0C349F2E; // halfword: checksum of the current settings' block
constexpr uint32_t kPanelSide = 0x0C349F2A;      // signed byte: which of the two layout records is used
constexpr uint32_t kSideAssets = 0x0C1A191C;     // byte per side: the asset group of the screen
constexpr uint32_t kReleaseTable = 0x0C165254;   // u32 asset group per index
constexpr uint32_t kReleaseIndex = 0x0C2DCEB8;   // u32 index into that table

// The settings record and the save block.
constexpr uint32_t kSettings = 0x0C2DB4B4;       // first byte: the panel side
constexpr uint32_t kSettingsFlags = 0x0C2DB4E4;  // u32: the merged 12-bit field
constexpr uint32_t kSettingsCount = 0x0C2DB4E8;  // u16: the merged halfword
constexpr uint32_t kSaveBlock = 0x0C2DBD9C;
constexpr uint32_t kSaveBlockBytes = 4380;
constexpr uint32_t kBlockCount = kSaveBlock + 4;  // halfword kept at the larger of the two copies
constexpr uint32_t kBlockFlags = kSaveBlock + 8;  // top 12 bits of the word: OR of the two copies
constexpr uint32_t kFlagsField = 12;              // bit field: offset 0 from the top, 12 bits
constexpr uint32_t kCountField = 16;              // bit field: the whole halfword
constexpr uint32_t kFileName = 0x0C17FD78;        // "VS2_DATA_CNF"
constexpr uint32_t kFileComment = 0x0C17FDB8;     // "VIRTUA STRIKER2  2000.1"
constexpr uint32_t kFileKind = 0, kIconOffset = 0;
constexpr uint32_t kRequiredBlocks = 12;
constexpr uint32_t kEngineWordWhileBusy = 0xFFFFFFFE;   // -2

// Phases and probe sub-modes (named after their message where vmu_screen.cpp does).
constexpr uint8_t kPhaseProbe = 0, kPhaseMessage7 = 5, kPhaseMessage21 = 11;
constexpr uint8_t kModeCount = 0, kModeReading = 3, kModeWriting = 4, kModeIdle = 6, kModeMessage13 = 7,
                  kModeAfterMessage7 = 12;

// Who called (the caller's own number), for the assets released when the check ends.
constexpr uint8_t kCallerMainMenu = 0, kCallerMatchEnd = 1, kCallerReleasingGroup11 = 3, kCallerClearingLayers = 7,
                  kCallerTitle = 9;
constexpr uint32_t kMainMenuGroup = 12, kGroup11 = 11, kMatchEndGroup = 10;
constexpr uint32_t kAssetGroupOnRestart = 25;

constexpr uint32_t kSlotCount = 8;
constexpr uint32_t kEitherPort = 2;
constexpr uint32_t kSeConfirm = 289, kSeCancel = 290;
constexpr uint8_t kChoiceLeave = 7;               // the request vmu_screen_transition_step's screen 7 acts on
constexpr uint8_t kCurtainDown = 20, kChoiceLifting = 1;
constexpr uint8_t kPanelClosing = 10;
constexpr uint8_t kAnswerOk = 1, kAnswerFailed = 2;
constexpr uint32_t kScreenForTransition = 7;
constexpr int32_t kEndedQuietly = 1;
constexpr float kTileGridDepth = 0x1.0624DCp-9f;  // 0.002 as the game stores it (0x3B03126E)

// The frame of the original: six saved registers, pr and 16 bytes of locals - the saved engine word at +0, the
// merged field's old value at +4 and the clock stamp at +8.
constexpr uint32_t kFrameBytes = 44;
constexpr uint32_t kSavedEngineWord = 0, kOldFlags = 4, kStampSlot = 8;

void set(uint32_t address, uint8_t value) { store<uint8_t>(address, value); }
uint8_t copy_of(uint32_t address) { return static_cast<uint8_t>(load<int8_t>(address)); }
uint32_t found_slot() { return load<uint8_t>(kFoundSlot); }
uint32_t message_slot() { return static_cast<uint32_t>(load<int8_t>(kMessageSlot)); }
bool pressed_a() { return call_game<int32_t>(kButtonA, kEitherPort) != 0; }
bool pressed_b() { return call_game<int32_t>(kButtonB, kEitherPort) != 0; }

// The panel side comes from the settings; the asset group of that side is brought in.
void load_side_assets() {
    set(kPanelSide, copy_of(kSettings));
    const uint8_t side = load<uint8_t>(kPanelSide);
    call_game(kAssetSlotUpdate, static_cast<uint32_t>(load<uint8_t>(kSideAssets + side)));
}

// The assets the caller had up are released.
void release_caller_assets(ContextPointer context, uint8_t caller) {
    switch (caller) {
        case kCallerMainMenu:
            call_game(kClearLayerFlags);
            call_game(kReleaseAssetGroup, kMainMenuGroup);
            break;
        case kCallerTitle: break;
        case kCallerReleasingGroup11:
            call_game(kClearLayerFlags);
            call_game(kReleaseAssetGroup, kGroup11);
            break;
        case kCallerMatchEnd:
            call_game(kReleaseAssetGroup, kMatchEndGroup);
            call_game(kReleaseAssetGroup, load<uint32_t>(kReleaseTable + (load<uint32_t>(kReleaseIndex) << 2)));
            call_game(kResetBanners, context);
            break;
        default: break;
    }
}

// A notice: A or B asks the curtain for request 7 (with the sound of B's state); the curtain's result is returned.
int32_t notice(uint32_t message, uint32_t slot) {
    call_game<int32_t>(kDrawPanel, message, slot);
    if (load<int8_t>(kChoice) == 0 && (pressed_a() || pressed_b())) {
        set(kChoice, kChoiceLeave);
        call_game(kPlaySe, pressed_b() ? kSeCancel : kSeConfirm);
    }
    return call_game<int32_t>(kTransitionStep, kScreenForTransition);
}

// Probe modes 0 and 6: checks the card for the file; when it is there, starts reading it. Either way the curtain is
// lowered fully and starts lifting.
void look_for_file(ContextPointer context, uint8_t caller) {
    set(kProbeMode, kModeIdle);
    {
        const PushedWords blocks{kRequiredBlocks};
        call_game<int32_t>(kGetSlotStatus, kFileName, message_slot(), kSlotStatus, 0u);
    }
    release_caller_assets(context, caller);
    if (load<uint8_t>(kSlotStatus) == 0) {
        set(kProbeMode, kModeReading);
        set(kActiveSlot, copy_of(kFoundSlot));
        // The checksum of the current settings is what save_check_valid compares the file with later.
        call_game(kPackSettings);
        store<uint16_t>(kLoadedChecksum, static_cast<uint16_t>(call_game<uint32_t>(kChecksumCompute)));
        if (call_game<uint32_t>(kReadFile, found_slot(), kFileName) != 0) set(kProbeMode, kModeMessage13);
    } else {
        load_side_assets();
        set(kProbeMode, kModeMessage13);
    }
    set(kFadeTimer, kCurtainDown);
    set(kChoice, kChoiceLifting);
}

// The file read differs from the settings: the settings are packed over it, keeping the OR of the two 12-bit
// fields and the larger of the two halfwords (also copied back into the settings record), and the file is written
// back. The engine word 0C1AA854 is -2 meanwhile. Returns vmu_build_file_header's result.
int32_t merge_and_write_back(const GuestFrame& frame) {
    store<uint32_t>(frame[kSavedEngineWord], call_game<uint32_t>(kGetEngineWord));
    call_game(kSetEngineWord, kEngineWordWhileBusy);
    store<uint16_t>(frame[kOldFlags], static_cast<uint16_t>(bitfield_extract_u32(kBlockFlags, kFlagsField)));
    const uint32_t oldCount = static_cast<uint32_t>(load<int16_t>(kBlockCount)) & 0xFFFF;
    call_game(kPackSettings);
    const uint32_t mergedFlags = load<uint16_t>(frame[kOldFlags]) | bitfield_extract_u32(kBlockFlags, kFlagsField);
    bitfield_store_u32(kBlockFlags, kFlagsField, mergedFlags);
    store<uint32_t>(kSettingsFlags, bitfield_extract_u32(kBlockFlags, kFlagsField));
    const uint32_t newCount = static_cast<uint32_t>(load<int16_t>(kBlockCount)) & 0xFFFF;
    if (static_cast<int32_t>(newCount) < static_cast<int32_t>(oldCount)) {
        bitfield_store_u16(kBlockCount, kCountField, oldCount);
    }
    store<uint16_t>(kSettingsCount, static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(kBlockCount)) & 0xFFFF));
    load_side_assets();

    call_game(kReadClockFields, frame[kStampSlot]);
    call_game(kChecksumCompute);
    int32_t result;
    {
        const PushedWords pushed{kIconOffset, frame[kStampSlot], kFileName, kFileComment};
        result = call_game<int32_t>(kBuildFileHeader, found_slot(), kSaveBlock, kFileKind, kSaveBlockBytes);
    }
    set(kProbeMode, kModeWriting);
    if (result != 0) set(kProbeMode, kModeMessage13);
    call_game(kSetEngineWord, load<uint32_t>(frame[kSavedEngineWord]));
    return result;
}

// Probe mode 3: once the card answers, opens the file into the save block. A damaged block goes to message 21; an
// unchanged one ends the check; otherwise the merged file is written back. Returns the end code (0 to go on).
int32_t read_file(const GuestFrame& frame) {
    if (call_game<int32_t>(kSlotReady, found_slot()) == 0) {
        set(kProbeMode, kModeMessage13);
        return 0;
    }
    if (call_game<int32_t>(kFileOpen, found_slot(), kSaveBlock, kFileName) == 0) return 0;
    set(kMessageSlot, copy_of(kFoundSlot));
    if (call_game<int32_t>(kChecksumVerify) == 0) {
        load_side_assets();
        set(kPhase, kPhaseMessage21);
        return 0;
    }
    if (call_game<int32_t>(kChecksumMatches) != 0 && load<int8_t>(kBuildStatus) == 0) return kEndedQuietly;
    return merge_and_write_back(frame);
}

// Probe mode 4: message 10 while the file is written (`slot` is the message slot as read on entry). Answer 1 goes
// on to message 7, answer 2 to message 13; while unanswered the panel is closed with "failed" when the card no
// longer answers, and with "ok" once file_is_open reports the card's transfer as no longer busy.
void writing_message(uint32_t slot) {
    const int32_t answer = call_game<int32_t>(kDrawPanel, 10u, slot);
    const uint8_t found = copy_of(kFoundSlot);
    if (answer == 1) {
        set(kMessageSlot, found);
        set(kPhase, kPhaseMessage7);
    } else if (answer == 2) {
        set(kProbeMode, kModeMessage13);
    } else if (answer == 0) {
        if (call_game<int32_t>(kSlotReady, static_cast<uint32_t>(found)) == 0) {
            set(kPanelTimer, kPanelClosing);
            set(kPanelAnswer, kAnswerFailed);
        } else if (call_game<int32_t>(kFileIsOpen, found_slot()) != 0) {
            set(kPanelAnswer, kAnswerOk);
            set(kPanelTimer, kPanelClosing);
        }
    }
    call_game<int32_t>(kTransitionStep, kScreenForTransition);
}

int32_t probe_step(const GuestFrame& frame, ContextPointer context, uint8_t caller, uint32_t slot) {
    switch (load<uint8_t>(kProbeMode)) {
        case kModeCount:
        case kModeIdle: look_for_file(context, caller); return 0;
        case kModeReading: return read_file(frame);
        case kModeWriting: writing_message(slot); return 0;
        case kModeMessage13: return notice(13, static_cast<uint32_t>(load<int8_t>(kFoundSlot)));
        default: return 0;
    }
}

// The tile grid behind the panels, except in the probe phase's idle, counting and reading modes.
bool draws_tile_grid() {
    if (load<int8_t>(kPhase) != 0) return true;
    const uint8_t mode = load<uint8_t>(kProbeMode);
    return mode != kModeCount && mode != kModeIdle && mode != kModeReading;
}

}  // namespace

// One frame of the check for `caller` (its low byte). Returns 0 while it runs, the end code on the call after it
// ended.
int32_t vmu_card_sync_step(ContextPointer context, uint32_t callerArgument) {
    GuestFrame frame(kFrameBytes);
    const uint8_t caller = static_cast<uint8_t>(callerArgument);
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    const uint8_t done = load<uint8_t>(kScreenDone);
    if (done != 0) {
        if (caller == kCallerClearingLayers) call_game(kAssetSlotUpdate, kAssetGroupOnRestart);
        call_game(kResetScreenVars, 0u);
        set(kProbeMode, kModeCount);
        return done;
    }
    if (draws_tile_grid()) call_game(kDrawTileGrid, kTileGridDepth);

    const uint32_t slot = message_slot();
    int32_t end = 0;
    if (static_cast<uint8_t>(slot) >= kSlotCount) {
        release_caller_assets(context, caller);
        end = kEndedQuietly;
    } else {
        switch (load<uint8_t>(kPhase)) {
            case kPhaseProbe: end = probe_step(frame, context, caller, slot); break;
            case kPhaseMessage21:
                set(kProbeMode, kModeMessage13);
                end = notice(21, message_slot());
                break;
            case kPhaseMessage7:
                set(kProbeMode, kModeAfterMessage7);
                end = notice(7, message_slot());
                break;
            default: break;
        }
    }
    if (end == 0) return 0;
    set(kScreenDone, static_cast<uint8_t>(end));
    if (caller == kCallerClearingLayers) call_game(kClearLayerFlags);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11E920, vmu_card_sync_step, game::save::vmu_card_sync_step)
