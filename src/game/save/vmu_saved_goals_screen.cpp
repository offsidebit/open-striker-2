// The memory card screen for goals saved to the card (vmu_saved_goals_screen_step): pick a card, list the goal
// files on it, read one and watch its replay. The phase byte selects the step:
//   0  choosing the card (vmu_slot_select_update); A asks for request 2, B for 7;
//   3  listing: the goal files of the card are collected (save_entry_scan) and the head of each - a 120-byte goal
//      record and its goal type - is read into the goal records from index 13 on;
//   4  the list (vmu_screen_draw_list): A reads the selected file (names of 12 characters), B leaves;
//   5  the replay plays; A, B and Start drive the pause flag and leaving.
// Requests are carried out under the curtain of vmu_screen_transition_step (screens 10, 11 and 12).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kDrawTileGrid = 0x0C0ED1B6;       // hud_draw_tile_grid(depth)
constexpr uint32_t kDrawTopStrip = 0x0C0ED294;       // hud_draw_top_strip(depth)
constexpr uint32_t kRefreshSlotEntries = 0x0C11DA0E; // (4, 0): refreshes the card slots' entries
constexpr uint32_t kSlotSelectUpdate = 0x0C11C4F2;   // vmu_slot_select_update(mode), on the context
constexpr uint32_t kButtonA = 0x0C1157E0;            // input_button_4_free(port selector)
constexpr uint32_t kButtonB = 0x0C115842;            // input_button_2_free(port selector)
constexpr uint32_t kPlaySe = 0x0C11603E;             // snd_play_se_command_2(effect)
constexpr uint32_t kLayerScale = 0x0C122638;         // sprite_layer_get_scale(layer) -> float
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kGetSlotRecord = 0x0C121F86;      // vmu_get_slot_record(slot) -> record
constexpr uint32_t kScanEntries = 0x0C121FCE;        // save_entry_scan(slot, entries, &count, types) -> nonzero
constexpr uint32_t kReadFileHead = 0x0C12213E;       // (slot, destination, name): reads the head of a file
constexpr uint32_t kCopyWords = 0x0C10CDD0;          // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kDrawList = 0x0C11CF4E;           // vmu_screen_draw_list(), on the context
constexpr uint32_t kSlotReady = 0x0C022A12;          // (slot) -> nonzero when the slot's device answers
constexpr uint32_t kReadFile = 0x0C1220E0;           // engine_ta_guarded_pair(slot, name) -> nonzero once started
constexpr uint32_t kFileOpen = 0x0C122104;           // file_open_handle(slot, destination, name)
constexpr uint32_t kDrawPanel = 0x0C11B3D0;          // vmu_draw_panel(message, slot) -> answer / 4 busy / 0
constexpr uint32_t kTransitionStep = 0x0C11DDEC;     // vmu_screen_transition_step(screen) -> result
constexpr uint32_t kShowGoalCaption = 0x0C11BF60;    // (caption), on the context
constexpr uint32_t kLoadSound = 0x0C1246BC;          // snd_channel_load_sound(sound, channel, flags)
constexpr uint32_t kPlayTrack = 0x0C115FE4;          // snd_play_track(track)
constexpr uint32_t kCueCommand = 0x0C115F88;         // snd_cue_cmd_12(level)

// Screen state.
constexpr uint32_t kFrameCounter = 0x0C349F38;   // word: frames since the screen opened
constexpr uint32_t kReturnFlag = 0x0C349F27;     // byte: set when a replay handed back (the step then returns 2)
constexpr uint32_t kPhase = 0x0C349F24;          // byte: screen phase
constexpr uint32_t kProbeMode = 0x0C345FA7;      // byte: sub-mode of the phase
constexpr uint32_t kActiveSlot = 0x0C345FA8;     // byte: slot of the card operation in progress
constexpr uint32_t kChoice = 0x0C349F1F;         // byte: 0 none, 1 curtain lifting, 2.. a pending request
constexpr uint32_t kScanIndex = 0x0C349F25;      // byte: the card slot chosen
constexpr uint32_t kCursor = 0x0C349F22;         // signed byte: the selected file of the list
constexpr uint32_t kFileCount = 0x0C349F23;      // signed byte: number of files listed
constexpr uint32_t kFirstShown = 0x0C349F29;     // byte: first row of the list's window
constexpr uint32_t kListLoaded = 0x0C349E34;     // byte set to 1 while the list is up
constexpr uint32_t kReplayTimer = 0x0C349F30;    // halfword cleared when the list is built
constexpr uint32_t kReplayFrames = 0x0C349F34;   // word: frames the replay has been shown
constexpr uint32_t kPaused = 0x0C349F21;         // byte: nonzero while the replay is held by A
constexpr uint32_t kBuildStatus = 0x0C349F1B;    // byte: status of the last block build
constexpr uint32_t kFileName = 0x0C349F00;       // 12 characters and a terminating zero
constexpr uint32_t kFileNameBytes = 12;
constexpr uint32_t kEntries = 0x0C349E36;        // 16 bytes per file found, starting with its name
constexpr uint32_t kEntryBytes = 16;
constexpr uint32_t kEntryTypes = 0x0C349ED6;     // filled by save_entry_scan
constexpr uint32_t kListGoalTypes = 0x0C349EE0;  // byte per file: its goal type
constexpr uint32_t kListCaptions = 0x0C349EEA;   // halfword per file: word +14 of its goal record
constexpr uint32_t kReplayFile = 0x0C345FB0;     // where the chosen file is read
constexpr uint32_t kGoalType = 0x0C2E48BC;       // goal_type: classification of the goal being replayed
constexpr uint32_t kRowLabel = 0x0C29E16A;       // byte: goal record shown in the list's label

// The goal records (goal_record, 120 bytes each); the files of the card go from index 13 on.
constexpr uint32_t kGoalRecords = 0x0C29E1A0;
constexpr uint32_t kGoalRecordBytes = 120;
constexpr uint32_t kFirstCardRecord = 13;
constexpr uint32_t kRecordCaption = 12;          // halfword: its low 12 bits are the caption
constexpr uint32_t kRecordCaptionMask = 4095;
constexpr uint32_t kRecordListCaption = 14;      // halfword copied into the list
constexpr uint32_t kRecordSide = 10;             // halfword with a 2-bit field: which team scored the goal
constexpr uint32_t kRecordScore = 16;            // word with the two 5-bit scores
constexpr uint32_t kSideField = 0x0402;          // offset 4 from the top, 2 bits
constexpr uint32_t kFirstScoreField = 5;         // offset 0, 5 bits
constexpr uint32_t kSecondScoreField = 0x1005;   // offset 16, 5 bits
constexpr uint32_t kFileHeadBytes = 128;         // the head read for each file: the record, the goal type at +126
constexpr uint32_t kFileHeadGoalType = 126;

// The replay player.
constexpr uint32_t kReplayReadPosition = 0x0C29E124;  // s32: frame being played
constexpr int32_t kReplayStartFrame = 16;
constexpr uint32_t kCtxMatchRecord = 12;         // context word: the match record, scores at +54 / +90
constexpr uint32_t kMatchFirstScore = 54, kMatchSecondScore = 90;
constexpr uint32_t kCtxPadPressed = 68;
constexpr uint32_t kPressedStart = 0x00080008;
constexpr uint32_t kHudFlags = 0x0C2D8198 + 280; // halfword; bit 3 holds the replay
constexpr uint32_t kHoldBit = 0x0008, kKeepOtherFlags = 0xFFF7;
constexpr uint32_t kCrowdSound = 578, kCrowdChannel = 11, kCrowdFlags = 4;
constexpr uint32_t kJingleFrame = 48, kJingleTrack = 53;
constexpr uint32_t kCueLevel = 127;

constexpr uint8_t kPhaseCards = 0, kPhaseListing = 3, kPhaseList = 4, kPhaseReplay = 5;
constexpr uint8_t kModeCount = 0, kModeReading = 2, kModeIdle = 6, kModeFailed = 8;
constexpr uint8_t kRequestPick = 2, kRequestLeave = 7;
constexpr uint32_t kScreenPick = 10, kScreenReplay = 11, kScreenReplayEnd = 12;
constexpr int32_t kResultReturned = 2;
constexpr uint32_t kEitherPort = 2;
constexpr uint32_t kSeConfirm = 289, kSeCancel = 290, kSeToggle = 297;
constexpr uint32_t kListMode = 4;
constexpr uint32_t kRowLabelBias = 13;

// The backdrop and the curtain sprite (as in vmu_screen_transition_step, here fully opaque).
constexpr float kTileGridDepth = 0x1.0624DCp-9f;  // 0.002 as the game stores it (0x3B03126E)
constexpr float kTopStripDepth = 0x1.057D14p-9f;  // 0.0019949996 (0x3B02BE8A)
constexpr uint32_t kCurtainSprite = 17856;
constexpr float kCurtainX = -1.0f, kCurtainY = -1.0f, kCurtainWidth = 85.0f, kCurtainHeight = 60.0f;
constexpr float kCurtainDepth = 0x1.333332p-2f;   // 0.3 as the game stores it (0x3E999999)
constexpr float kOpaque = 1.0f;

// The frame of the original: six saved registers, fr15, fr14, pr, MACL and 152 bytes of locals; the head of each
// listed file is read into the locals at +24.
constexpr uint32_t kFrameBytes = 192;
constexpr uint32_t kFileHeadSlot = 24;

void set(uint32_t address, uint8_t value) { store<uint8_t>(address, value); }
uint8_t copy_of(uint32_t address) { return static_cast<uint8_t>(load<int8_t>(address)); }
uint32_t chosen_slot() { return load<uint8_t>(kScanIndex); }
uint32_t cursor() { return static_cast<uint32_t>(load<int8_t>(kCursor)); }
bool pressed_a() { return call_game<int32_t>(kButtonA, kEitherPort) != 0; }
bool pressed_b() { return call_game<int32_t>(kButtonB, kEitherPort) != 0; }
void play(uint32_t effect) { call_game(kPlaySe, effect); }
int32_t replay_position() { return load<int32_t>(kReplayReadPosition) - kReplayStartFrame; }

void set_hud_flags(uint32_t value) { store<uint16_t>(kHudFlags, static_cast<uint16_t>(value)); }
uint32_t hud_flags() { return static_cast<uint32_t>(load<int16_t>(kHudFlags)); }

void draw_backdrop() {
    call_game(kDrawTileGrid, kTileGridDepth);
    call_game(kDrawTopStrip, kTopStripDepth);
}

// A or B asks for "leave" (request 7), with the sound of B's state.
void leave_on_a_or_b() {
    if (!pressed_a() && !pressed_b()) return;
    set(kChoice, kRequestLeave);
    play(pressed_b() ? kSeCancel : kSeConfirm);
}

// Copies the name of list entry `index` into the name buffer, with its terminating zero.
void copy_entry_name(uint32_t index) {
    const uint32_t name = kEntries + index * kEntryBytes;
    for (uint32_t i = 0; i < kFileNameBytes; ++i) set(kFileName + i, copy_of(name + i));
    set(kFileName + kFileNameBytes, 0);
}

int32_t choose_card(ContextPointer context) {
    draw_backdrop();
    set(kProbeMode, kModeIdle);
    call_game(kRefreshSlotEntries, 4u, 0u);
    call_game(kSlotSelectUpdate, context, 4u);
    if (load<int8_t>(kChoice) == 0) {
        if (pressed_a()) {
            set(kChoice, kRequestPick);
            play(kSeConfirm);
        } else if (pressed_b()) {
            set(kChoice, kRequestLeave);
            play(kSeCancel);
        }
    }
    return call_game<int32_t>(kTransitionStep, kScreenPick);
}

// Collects the goal files of the chosen card and reads the head of each into the goal records; the list follows.
void build_list(const GuestFrame& frame) {
    const float scale = call_game<float>(kLayerScale, 0u);
    call_game(kDrawSpriteAlpha, kCurtainSprite, kCurtainX, kCurtainY, kCurtainWidth, kCurtainHeight,
              scale * kCurtainDepth, kOpaque);
    set(kProbeMode, kModeIdle);
    set(kCursor, 0);
    set(kFileCount, 0);
    set(kFirstShown, 0);
    const uint32_t slotRecord = call_game<uint32_t>(kGetSlotRecord, chosen_slot());
    if (load<int16_t>(slotRecord) == 0) {
        set(kPhase, kPhaseCards);
        return;
    }
    if (call_game<int32_t>(kScanEntries, chosen_slot(), kEntries, kFileCount, kEntryTypes) != 0) {
        set(kPhase, kPhaseCards);
    }
    set(kPhase, kPhaseList);
    store<int16_t>(kReplayTimer, 0);
    const uint32_t head = frame[kFileHeadSlot];
    for (int32_t i = 0; i < load<int8_t>(kFileCount); ++i) {
        const uint32_t index = static_cast<uint32_t>(i);
        copy_entry_name(index);
        call_game(kReadFileHead, chosen_slot(), head, kFileName);
        const uint32_t record = kGoalRecords + (kFirstCardRecord + index) * kGoalRecordBytes;
        call_game(kCopyWords, record, head, kGoalRecordBytes);
        set(kListGoalTypes + index, copy_of(head + kFileHeadGoalType));
        store<int16_t>(kListCaptions + 2 * index, load<int16_t>(record + kRecordListCaption));
    }
    static_assert(kFileHeadSlot + kFileHeadBytes <= kFrameBytes, "the file head fits in the locals");
}

// The list itself: the cursor's file is read on A (B or an empty list leaves).
void list_step(ContextPointer context) {
    set(kProbeMode, kModeIdle);
    call_game(kDrawList, context, kListMode);
    set(kRowLabel, static_cast<uint8_t>(load<int8_t>(kCursor) + kRowLabelBias));
    if (call_game<int32_t>(kSlotReady, chosen_slot()) == 0) {
        set(kProbeMode, kModeCount);
        set(kPhase, kPhaseCards);
    }
    if (load<int8_t>(kChoice) != 0) return;
    if (load<int8_t>(kFileCount) == 0) {
        leave_on_a_or_b();
        return;
    }
    if (pressed_a()) {
        set(kProbeMode, kModeReading);
        set(kActiveSlot, copy_of(kScanIndex));
        copy_entry_name(cursor());
        if (call_game<uint32_t>(kReadFile, chosen_slot(), kFileName) != 0) set(kProbeMode, kModeFailed);
        play(kSeConfirm);
    } else if (pressed_b()) {
        set(kChoice, kRequestLeave);
        play(kSeCancel);
    }
}

// Message 9 while the file is read; once it is there, request 2 starts the replay with the file's goal type.
void read_step(uint32_t messageSlot) {
    call_game<int32_t>(kDrawPanel, 9u, messageSlot);
    if (call_game<int32_t>(kSlotReady, chosen_slot()) == 0) {
        set(kProbeMode, kModeFailed);
        return;
    }
    if (call_game<int32_t>(kFileOpen, chosen_slot(), kReplayFile, kFileName) == 0) return;
    if (load<int8_t>(kBuildStatus) != 0) {
        set(kProbeMode, kModeFailed);
        return;
    }
    set(kChoice, kRequestPick);
    store<uint32_t>(kGoalType, load<uint8_t>(kListGoalTypes + cursor()));
}

int32_t list_phase(ContextPointer context) {
    draw_backdrop();
    set(kListLoaded, 1);
    set_hud_flags(hud_flags() & kKeepOtherFlags);
    const uint32_t messageSlot = static_cast<uint32_t>(load<int8_t>(kScanIndex));
    switch (load<uint8_t>(kProbeMode)) {
        case kModeCount:
        case kModeIdle: list_step(context); break;
        case kModeReading: read_step(messageSlot); break;
        case kModeFailed:
            call_game<int32_t>(kDrawPanel, 15u, messageSlot);
            leave_on_a_or_b();
            break;
        default: break;
    }
    return call_game<int32_t>(kTransitionStep, kScreenReplay);
}

// The 5-bit score field `packed` of the goal record.
uint32_t score_of(uint32_t record, uint32_t packed) { return bitfield_extract_u32(record + kRecordScore, packed); }
// One less, but 0 when that is negative as a signed byte.
uint32_t one_less_clamped(uint32_t score) { return static_cast<int8_t>(score - 1) < 0 ? 0 : score - 1; }

// On the replay's first frame the match record gets the score before the goal: the scoring team's count less one.
void set_score_before_goal(ContextPointer context, uint32_t record) {
    uint32_t first, second;
    if ((bitfield_extract_s16(record + kRecordSide, kSideField) & 0xFFFF) == 0) {
        first = one_less_clamped(score_of(record, kFirstScoreField));
        second = score_of(record, kSecondScoreField);
    } else {
        first = score_of(record, kFirstScoreField);
        second = one_less_clamped(score_of(record, kSecondScoreField));
    }
    const auto match = [&] { return load<uint32_t>(context.address + kCtxMatchRecord); };   // read for each store
    store<uint8_t>(match() + kMatchFirstScore, static_cast<uint8_t>(first));
    store<uint8_t>(match() + kMatchSecondScore, static_cast<uint8_t>(second));
}

// The replay's buttons: A toggles the hold (with "leave" when held), B releases it, Start (or B without a hold)
// toggles the HUD's hold bit once the replay has moved.
void replay_buttons(ContextPointer context) {
    if (pressed_a()) {
        if (load<int8_t>(kPaused) != 0) {
            set(kChoice, kRequestLeave);
            play(kSeConfirm);
            call_game(kCueCommand, kCueLevel);
        } else if ((load<uint16_t>(kHudFlags) & kHoldBit) != 0) {
            play(kSeCancel);
            set_hud_flags(hud_flags() & kKeepOtherFlags);
        }
        return;
    }
    if (hud_flags() != 0 && pressed_b()) {
        play(kSeCancel);
        set(kPaused, 0);
        set_hud_flags(hud_flags() & kKeepOtherFlags);
        return;
    }
    if ((load<uint32_t>(context.address + kCtxPadPressed) & kPressedStart) == 0 && !pressed_b()) return;
    if (replay_position() == 0) return;
    const uint32_t flags = hud_flags();
    set_hud_flags(flags != 0 ? flags & kKeepOtherFlags : flags | kHoldBit);
    play(kSeToggle);
}

int32_t replay_phase(ContextPointer context) {
    const uint32_t recordOffset = multiply_32(cursor() + kFirstCardRecord, kGoalRecordBytes);
    const uint32_t record = kGoalRecords + recordOffset;
    if (replay_position() == 1) set_score_before_goal(context, record);
    if (replay_position() >= 1) {
        const uint32_t offset = multiply_32(cursor() + kFirstCardRecord, kGoalRecordBytes);
        const uint32_t caption = static_cast<uint32_t>(load<int16_t>(kGoalRecords + kRecordCaption + offset));
        call_game(kShowGoalCaption, context, caption & kRecordCaptionMask);
    }
    if (load<uint32_t>(kReplayFrames) == 0) call_game(kLoadSound, kCrowdSound, kCrowdChannel, kCrowdFlags);
    const uint32_t frames = load<uint32_t>(kReplayFrames);
    store<uint32_t>(kReplayFrames, frames + 1);
    if (frames == kJingleFrame) call_game(kPlayTrack, kJingleTrack);
    set(kProbeMode, kModeCount);
    if (load<int8_t>(kChoice) == 0 && replay_position() >= 1) replay_buttons(context);
    const int32_t result = call_game<int32_t>(kTransitionStep, kScreenReplayEnd);
    return result != 0 ? result : kResultReturned;
}

}  // namespace

// One frame of the screen. Returns the curtain's result in the card, list and replay phases (2 from the replay
// when that is 0), otherwise 2 when a replay has handed back and 0.
int32_t vmu_saved_goals_screen_step(ContextPointer context) {
    const SavedMacl savedMacl;
    GuestFrame frame(kFrameBytes);
    int32_t result = 0;
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    if (load<int8_t>(kReturnFlag) != 0) result = kResultReturned;
    switch (load<uint8_t>(kPhase)) {
        case kPhaseCards: return choose_card(context);
        case kPhaseListing: build_list(frame); return result;
        case kPhaseList: return list_phase(context);
        case kPhaseReplay: return replay_phase(context);
        default: return result;
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1218F0, vmu_saved_goals_screen_step, game::save::vmu_saved_goals_screen_step)
