// The memory card screen that saves or loads one part of the save file (vmu_file_screen_step), one frame per call.
//
// The argument is the operation. The file is always VS2_DATA_CNF; the operation decides which part of its block is
// used: up to 2 the settings, 3..7 the replay section, 8 and up the record section. The callers seen: the menu at
// 0C112670 passes 0..2 (0 saves and 1 loads the settings), 0C1202AE passes 6 + its argument (6 saves and 7 loads
// the replay), vmu_screen_frame passes 8 + its argument (8 saves and 9 loads the record).
//
// The phase byte selects what the frame does: the start prompt, the card phase (finding the file on the chosen
// card, the overwrite question, reading, writing, and the "create a file" question when the card has none), the
// choice of a card, the free-block check, and the closing messages. Requests go to vmu_screen_transition_step
// through the choice byte (screen 6, or screen 5 for the free-block check); the frame returns that function's
// result where the original keeps it, 2 on the first frame of a replay operation, and 0 elsewhere.
//
// Messages are shown with vmu_draw_panel, which returns the answer once its fade has run (1..3), 4 while it is busy
// and 0 while idle; storing an answer and a fade timer of 10 into the panel closes it.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPlayTrack = 0x0C115FE4;          // snd_play_track(track)
constexpr uint32_t kDrawTileGrid = 0x0C0ED1B6;       // hud_draw_tile_grid(depth)
constexpr uint32_t kDrawTopStrip = 0x0C0ED294;       // hud_draw_top_strip(depth)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;     // hud_draw_unit_sprite(asset, x, y, depth)
constexpr uint32_t kDrawPrompt = 0x0C11AE5A;         // vmu_screen_draw_prompt(selector, operation)
constexpr uint32_t kDrawPanel = 0x0C11B3D0;          // vmu_draw_panel(message, slot) -> answer / 4 busy / 0
constexpr uint32_t kPanelFinish = 0x0C11B152;        // (3), also called after the panels of messages 1 and 20
constexpr uint32_t kTransitionStep = 0x0C11DDEC;     // vmu_screen_transition_step(screen) -> result
constexpr uint32_t kButtonA = 0x0C1157E0;            // input_button_4_free(port selector) -> nonzero when pressed
constexpr uint32_t kButtonB = 0x0C115842;            // input_button_2_free(port selector)
constexpr uint32_t kPlaySe = 0x0C11603E;             // snd_play_se_command_2(effect)
constexpr uint32_t kCountPresent = 0x0C11D830;       // vmu_count_present(name, blocks, &status) -> count
constexpr uint32_t kGetSlotStatus = 0x0C11D764;      // vmu_get_slot_status(name, slot, &status, flag; blocks)
constexpr uint32_t kGetSlotRecord = 0x0C121F86;      // vmu_get_slot_record(slot) -> record
constexpr uint32_t kSlotSelectUpdate = 0x0C11C4F2;   // vmu_slot_select_update(mode)
constexpr uint32_t kUpdatePresentBits = 0x0C11D912;  // vmu_update_present_bits()
constexpr uint32_t kUpdateFlags = 0x0C11D996;        // vmu_mark_config_file_slots()
constexpr uint32_t kSlotReady = 0x0C022A12;          // (slot) -> nonzero when the slot's device answers
constexpr uint32_t kStartAccess = 0x0C1220E0;        // engine_ta_guarded_pair(slot, name) -> nonzero when refused
constexpr uint32_t kFileOpen = 0x0C122104;  // file_open_handle(slot, destination, name) -> nonzero once read
constexpr uint32_t kFileIsOpen = 0x0C1222A4;  // file_is_open(slot) -> nonzero once the transfer is over
constexpr uint32_t kChecksumVerify = 0x0C11DD78;  // save_checksum_verify() -> nonzero when the block is valid
constexpr uint32_t kChecksumCompute = 0x0C11DD38;  // save_checksum_compute()
constexpr uint32_t kUnpackSettings = 0x0C112CA6;  // save_unpack_settings_record()
constexpr uint32_t kPackSettings = 0x0C112874;  // save_pack_settings_record()
constexpr uint32_t kPackOptionFlags = 0x0C119102;  // option_pack_flags()
constexpr uint32_t kReadClockFields = 0x0C1222CA;  // rtc_read_fields(destination)
constexpr uint32_t kBuildFileHeader = 0x0C1221C0;  // vmu_build_file_header(port, data, kind, bytes; 4 stack words)

// Screen state.
constexpr uint32_t kFrameCounter = 0x0C349F38;  // word: frames since the screen opened
constexpr uint32_t kPhase = 0x0C349F24;  // byte: screen phase (Phase)
constexpr uint32_t kProbeMode = 0x0C345FA7;  // byte: sub-mode of the card phase (ProbeMode)
constexpr uint32_t kActiveSlot = 0x0C345FA8;  // byte: slot of the card operation in progress
constexpr uint32_t kChoice = 0x0C349F1F;  // byte: 0 none, 1 curtain lifting, 2.. a pending request
constexpr uint32_t kMessageSlot = 0x0C349F16;  // byte: slot named by the messages, >= 8: the card has no file
constexpr uint32_t kFoundSlot = 0x0C349F45;  // byte: slot the file is read from and written to
constexpr uint32_t kScanIndex = 0x0C349F25;  // byte: slot being examined / written
constexpr uint32_t kCursorSlot = 0x0C349F20;  // signed byte: slot under the cursor, >= 8 none
constexpr uint32_t kPresentMask = 0x0C349F26;  // byte: bit per slot that holds a card
constexpr uint32_t kSlotStatus = 0x0C349F44;  // byte: status written by the slot checks (0 = file found)
constexpr uint32_t kSlotChosen = 0x0C349E33;  // byte: 1 once a card has been chosen on this screen
constexpr uint32_t kOverwriteConfirmed = 0x0C349F1D;  // byte: 1 once the overwrite question was answered "yes"
constexpr uint32_t kQuestionChoice = 0x0C349F21;  // byte: yes (1) / no (0) of the questions
constexpr uint32_t kPanelAnswer = 0x0C349F19;  // byte: the message panel's state (an answer closes it)
constexpr uint32_t kPanelTimer = 0x0C349F1A;  // byte: the message panel's fade timer
constexpr uint32_t kPanelMessage = 0x0C349E32;  // byte: message last shown by the panel
constexpr uint32_t kBuildStatus = 0x0C349F1B;  // byte: status of the last block build

// The save file and the block it holds.
constexpr uint32_t kFileName = 0x0C17FD78;  // "VS2_DATA_CNF"
constexpr uint32_t kFileComment = 0x0C17FDB8;  // "VIRTUA STRIKER2  2000.1"
constexpr uint32_t kFileKind = 0, kIconOffset = 0;
constexpr uint32_t kSaveBlock = 0x0C2DBD9C;
constexpr uint32_t kSaveBlockBytes = 4380;
constexpr uint32_t kBlockCount = kSaveBlock + 4;  // halfword kept at the larger of the file's and the settings'
constexpr uint32_t kBlockFlags = kSaveBlock + 8;  // top 12 bits of the word: OR of the file's and the settings'
constexpr uint32_t kFlagsField = 12;  // bit field: offset 0 from the top, 12 bits
constexpr uint32_t kCountField = 16;  // bit field: the whole halfword
constexpr uint32_t kSettingsFlags = 0x0C2DB4E4;  // u32: the merged 12-bit field, copied back
constexpr uint32_t kSettingsCount = 0x0C2DB4E8;  // u16: the merged halfword, copied back
// The two optional sections of the block, each led by its "present" byte, and the game's copies of them. Both
// directions copy the whole section, present byte included.
constexpr uint32_t kReplaySection = 0x0C2DC45C;
constexpr uint32_t kReplayBuffer = 0x0C2DA634;
constexpr uint32_t kReplayBytes = 2412;
constexpr uint32_t kRecordSection = 0x0C2DCDC8;
constexpr uint32_t kRecordBuffer = 0x0C2DB3DC;
constexpr uint32_t kRecordBytes = 196;
constexpr uint8_t kSectionPresent = 1;
constexpr uint32_t kRequiredBlocks = 12;  // blocks the file needs
constexpr uint32_t kRecordFreeBlocks = 58;  // u16 of the slot record

// The title row: sprite 20518 centred on the 80-unit row by the width of layout entry 0C1A8B7C (its raw width byte
// at +4), at y 24.
constexpr uint32_t kTitleLayoutWidth = 0x0C1A8B7C + 4;
constexpr uint32_t kTitleSprite = 20518;
constexpr int32_t kRowWidth = 80;
constexpr float kLayoutUnit = 8.0f, kTitleY = 24.0f;
constexpr float kTileGridDepth = 0x1.0624DCp-9f;  // 0.002 as the game stores it (0x3B03126E)
constexpr float kTopStripDepth = 0x1.057D14p-9f;  // 0.0019949996 (0x3B02BE8A)
constexpr float kTitleDepth = 0x1.0385C4p-9f;  // 0.0019799997 (0x3B01C2E2)

// The jingle played on the screen's 32nd frame.
constexpr uint32_t kJingleFrame = 32, kJingleTrack = 40;

enum Phase : uint8_t {
    kPhaseStart = 0,
    kPhaseCard = 1,
    kPhaseFreeBlocks = 2,
    kPhaseSaved = 5,
    kPhaseLoaded = 6,
    kPhaseCreated = 7,
    kPhaseNothingToLoad = 8,
    kPhaseSlotSelect = 10,
    kPhaseDamaged = 11,
    kPhaseLastMessage = 13,
};
// Sub-modes of the card phase (some also stored by the other phases).
enum ProbeMode : uint8_t {
    kModeLookUp = 0,
    kModeRead = 2,
    kModeWrite = 3,
    kModeWriting = 4,
    kModeIdle = 6,
    kModeFailed = 7,
    kModeCreateFailed = 9,
    kModeOverwrite = 11,
    kModeShown = 12,
};

// Requests for vmu_screen_transition_step. Those that depend on the part of the file come in threes (settings,
// replay, record): the "go on" ones start the save on screen 5; on screen 6 the first returns to the card phase and
// the other two close the screens. The "end" ones return to the start phase on screen 6 (the last two with the
// result 3, leaving).
constexpr uint8_t kRequestNoRoom = 5;  // screen 5: back to the card phase
constexpr uint8_t kRequestExit = 7;  // screen 6 has no case for it: probe mode 0, the caller gets 1
constexpr uint8_t kRequestCreateFile = 15;  // screen 6: on to the free-block check of the card under the cursor
constexpr uint8_t kRequestGoOnFirst = 9, kRequestEndFirst = 12;
constexpr uint32_t kScreenSave = 5, kScreenStart = 6;

constexpr uint32_t kPromptStart = 0, kPromptCard = 1;  // vmu_screen_draw_prompt's selector
constexpr uint32_t kPanelFinishMode = 3;
constexpr uint32_t kSelectMode = 0;
constexpr uint8_t kStatusFound = 0, kStatusLoadFallback = 1, kStatusCleared = 0xFF;
constexpr uint8_t kNoSlot = 0xFF, kNoFileSlot = 8;
constexpr int8_t kSlotCount = 8;
constexpr uint8_t kAnswerOk = 1, kAnswerFailed = 2;
constexpr uint8_t kPanelClosing = 10;  // fade timer stored with an answer
constexpr int32_t kResultReplayStarted = 2;  // returned by the replay operations on their first frame

constexpr uint32_t kEitherPort = 2;
// The context word +68 holds the buttons pressed this frame, port 0 in the low half and port 1 in the high half;
// the original builds these masks from the port selector 2 ("either"), giving both halves.
constexpr uint32_t kCtxPadPressed = 68;
constexpr uint32_t kPressedRight = 0x00800080, kPressedLeft = 0x00400040;
constexpr uint32_t kSeConfirm = 289, kSeCancel = 290, kSeCursor = 292;

// The frame of the original: pr and 40 bytes of locals. Only these are handed to game code or read back: the
// clock stamp at +16 (filled by rtc_read_fields, passed to vmu_build_file_header) and the old count and flags the
// settings merge keeps at +2 and +4.
constexpr uint32_t kFrameBytes = 44;
constexpr uint32_t kOldCountSlot = 2, kOldFlagsSlot = 4, kStampSlot = 16;

// The part of the file an operation works on.
enum class Part : uint8_t { kSettings, kReplay, kRecord };

struct Operation {
    int8_t code;

    // As the game functions receive it: the signed byte, sign-extended.
    uint32_t argument() const { return static_cast<uint32_t>(static_cast<int32_t>(code)); }
    Part part() const { return code <= 2 ? Part::kSettings : code <= 7 ? Part::kReplay : Part::kRecord; }
    // The operations that write the file (their failure notice is message 13, the others' 12).
    bool writes() const { return code == 0 || code == 6 || code == 8; }
    bool loads() const { return code == 1 || code == 7 || code == 9; }
    uint8_t go_on_request() const { return static_cast<uint8_t>(kRequestGoOnFirst + static_cast<uint8_t>(part())); }
    uint8_t end_request() const { return static_cast<uint8_t>(kRequestEndFirst + static_cast<uint8_t>(part())); }
};

void set(uint32_t address, uint8_t value) { store<uint8_t>(address, value); }
uint8_t copy_of(uint32_t address) { return static_cast<uint8_t>(load<int8_t>(address)); }
// A slot byte as the card functions take it (zero-extended) and as the panel takes it (sign-extended).
uint32_t slot(uint32_t address) { return load<uint8_t>(address); }
uint32_t signed_slot(uint32_t address) { return static_cast<uint32_t>(load<int8_t>(address)); }
bool no_choice() { return load<int8_t>(kChoice) == 0; }

bool pressed_a() { return call_game<int32_t>(kButtonA, kEitherPort) != 0; }
bool pressed_b() { return call_game<int32_t>(kButtonB, kEitherPort) != 0; }
bool pressed_a_or_b() { return pressed_a() || pressed_b(); }
void play(uint32_t effect) { call_game(kPlaySe, effect); }
// The answer sound, chosen by asking for B once more.
void play_answer_sound() { play(pressed_b() ? kSeCancel : kSeConfirm); }

int32_t draw_panel(uint32_t message, uint32_t slotArgument) {
    return call_game<int32_t>(kDrawPanel, message, slotArgument);
}
void draw_prompt(uint32_t selector, const Operation& op) { call_game(kDrawPrompt, selector, op.argument()); }
int32_t transition(uint32_t screen) { return call_game<int32_t>(kTransitionStep, screen); }
void close_panel(uint8_t answer) {
    set(kPanelAnswer, answer);
    set(kPanelTimer, kPanelClosing);
}

// (kRowWidth - width) / 2, rounded toward zero as the original's addc/shar does.
int32_t centred_in_row(uint32_t width) {
    const int32_t margin = kRowWidth - static_cast<int32_t>(width);
    return (margin + (0 > margin ? 1 : 0)) >> 1;
}

// The tile grid, the top strip and the title.
void draw_backdrop() {
    call_game(kDrawTileGrid, kTileGridDepth);
    call_game(kDrawTopStrip, kTopStripDepth);
    const float x = static_cast<float>(centred_in_row(load<uint8_t>(kTitleLayoutWidth))) * kLayoutUnit;
    call_game(kDrawUnitSprite, kTitleSprite, x, kTitleY, kTitleDepth);
}

// Right selects "no" and left "yes", with the cursor sound when the answer changes.
void move_question_cursor(ContextPointer context) {
    if ((load<uint32_t>(context.address + kCtxPadPressed) & kPressedRight) != 0) {
        if (load<int8_t>(kQuestionChoice) != 0) play(kSeCursor);
        set(kQuestionChoice, 0);
    }
    if ((load<uint32_t>(context.address + kCtxPadPressed) & kPressedLeft) != 0) {
        if (load<int8_t>(kQuestionChoice) == 0) play(kSeCursor);
        set(kQuestionChoice, 1);
    }
}

// Starts an access to the file on the found slot in `mode`; true when the card refused it.
bool start_access(uint8_t mode) {
    set(kProbeMode, mode);
    set(kActiveSlot, copy_of(kFoundSlot));
    return call_game<int32_t>(kStartAccess, slot(kFoundSlot), kFileName) != 0;
}

// While the panel shows no answer: closes it with "failed" when the card in `slotAddress` no longer answers, and
// with "ok" once file_is_open reports the transfer over.
void close_panel_when_written(uint32_t slotAddress) {
    if (call_game<int32_t>(kSlotReady, slot(slotAddress)) == 0) {
        close_panel(kAnswerFailed);
    } else if (call_game<int32_t>(kFileIsOpen, slot(slotAddress)) != 0) {
        close_panel(kAnswerOk);
    }
}

bool block_damaged() { return call_game<int32_t>(kChecksumVerify) == 0 || load<int8_t>(kBuildStatus) != 0; }

// --- The card phase ---------------------------------------------------------------------------------------------

// Status other than "found": message 13 (writing operations) or 12. Answer 1 forgets the slot and goes back to the
// card choice; while unanswered, A or B closes the panel.
void status_message(const Operation& op) {
    const int32_t answer = draw_panel(op.writes() ? 13 : 12, signed_slot(kFoundSlot));
    if (answer == kAnswerOk) {
        set(kSlotStatus, kStatusCleared);
        set(kFoundSlot, kNoSlot);
        set(kPhase, kPhaseSlotSelect);
        return;
    }
    if (answer != 0 || !pressed_a_or_b()) return;
    set(kPanelTimer, kPanelClosing);
    set(kPanelAnswer, kAnswerOk);
    play_answer_sound();
}

// Probe modes 0 and 6: looks for the file on the message slot. A settings load turns statuses 2 and 3 into 1 (what
// those codes mean is not known).
// With the file there, saving the settings asks the overwrite question first, the other saves start writing and
// the loads start reading. For the settings, a card that no longer answers sends the screen back to the card
// choice (the mode is still set as above).
void look_for_file(const Operation& op) {
    set(kProbeMode, kModeIdle);
    {
        const PushedWords blocks{kRequiredBlocks};
        call_game<int32_t>(kGetSlotStatus, kFileName, signed_slot(kMessageSlot), kSlotStatus, 0u);
    }
    if (op.code == 1 && (load<uint8_t>(kSlotStatus) == 2 || load<uint8_t>(kSlotStatus) == 3)) {
        set(kSlotStatus, kStatusLoadFallback);
    }
    if (load<uint8_t>(kSlotStatus) != kStatusFound) {
        status_message(op);
        return;
    }
    if (op.part() == Part::kSettings) {
        if (call_game<int32_t>(kSlotReady, slot(kFoundSlot)) == 0) set(kPhase, kPhaseSlotSelect);
        if (op.code == 0) {
            set(kProbeMode, kModeOverwrite);
            set(kActiveSlot, copy_of(kFoundSlot));
        } else if (op.code == 1) {
            if (start_access(kModeRead)) set(kProbeMode, kModeFailed);
        }
        return;
    }
    switch (op.code) {
        case 6:
        case 8:
            if (start_access(kModeWrite)) set(kProbeMode, kModeFailed);
            break;
        case 7:
        case 9:
            if (start_access(kModeRead)) set(kProbeMode, kModeFailed);
            break;
        default: break;
    }
}

// Probe mode 11: message 18, "overwrite?" with a yes / no cursor. A on "yes" starts writing; A on "no" or B forgets
// the card (back to the card choice). The original asks for A again after a "yes".
int32_t overwrite_question(ContextPointer context) {
    call_game(kPanelFinish, kPanelFinishMode);
    draw_panel(18, signed_slot(kMessageSlot));
    move_question_cursor(context);
    if (load<int8_t>(kQuestionChoice) != 0 && pressed_a()) {
        set(kOverwriteConfirmed, 1);
        if (start_access(kModeWrite)) set(kProbeMode, kModeFailed);
        play(kSeConfirm);
    }
    const bool cancel = (load<int8_t>(kQuestionChoice) == 0 && pressed_a()) || (!pressed_a() && pressed_b());
    if (cancel) {
        set(kSlotChosen, 0);
        set(kProbeMode, kModeIdle);
        play(kSeCancel);
    }
    return transition(kScreenStart);
}

// Nothing of the wanted part in the file.
void nothing_to_load() {
    set(kProbeMode, kModeIdle);
    set(kPhase, kPhaseNothingToLoad);
}

// The block was read: unless it is damaged (message 21), the operation's part is taken from it - the settings
// unpacked, or the section copied out when its present byte is set - and the loaded message follows.
void load_part(const Operation& op) {
    if (block_damaged()) {
        set(kPhase, kPhaseDamaged);
        return;
    }
    set(kMessageSlot, copy_of(kFoundSlot));
    set(kPhase, kPhaseLoaded);
    set(kProbeMode, kModeLookUp);
    switch (op.part()) {
        case Part::kSettings: call_game(kUnpackSettings); break;
        case Part::kReplay:
            if (load<int8_t>(kReplaySection) != 0) {
                copy_words_unrolled(kReplayBuffer, kReplaySection, kReplayBytes);
            } else {
                nothing_to_load();
            }
            break;
        case Part::kRecord:
            if (load<int8_t>(kRecordSection) != 0) {
                copy_bytes(kRecordBuffer, kRecordSection, kRecordBytes);
            } else {
                nothing_to_load();
            }
            break;
    }
    call_game(kPackOptionFlags);
}

// Probe mode 2: message 9 while the file is read. Answer 1 takes the part from the block, answer 2 shows the failure
// notice; while unanswered the panel is closed with "failed" when the card no longer answers and with "ok" once
// file_open_handle has read the file into the save block.
void read_file(const Operation& op) {
    const int32_t answer = draw_panel(9, signed_slot(kMessageSlot));
    if (answer == kAnswerOk) {
        load_part(op);
        return;
    }
    if (answer == kAnswerFailed) {
        set(kProbeMode, kModeFailed);
        return;
    }
    if (answer != 0) return;
    if (call_game<int32_t>(kSlotReady, slot(kFoundSlot)) == 0) {
        close_panel(kAnswerFailed);
        return;
    }
    if (call_game<int32_t>(kFileOpen, slot(kFoundSlot), kSaveBlock, kFileName) != 0) close_panel(kAnswerOk);
}

// The current settings are packed over the block read from the card, keeping the OR of the two 12-bit fields and
// the larger of the two halfwords (both copied back into the settings record).
void merge_settings(const GuestFrame& frame) {
    store<uint16_t>(frame[kOldFlagsSlot], static_cast<uint16_t>(bitfield_extract_u32(kBlockFlags, kFlagsField)));
    store<uint16_t>(frame[kOldCountSlot], static_cast<uint16_t>(load<int16_t>(kBlockCount)));
    call_game(kPackSettings);
    const uint32_t packedFlags = bitfield_extract_u32(kBlockFlags, kFlagsField);
    bitfield_store_u32(kBlockFlags, kFlagsField, load<uint16_t>(frame[kOldFlagsSlot]) | packedFlags);
    store<uint32_t>(kSettingsFlags, bitfield_extract_u32(kBlockFlags, kFlagsField));
    const uint32_t oldCount = load<uint16_t>(frame[kOldCountSlot]);
    const uint32_t newCount = static_cast<uint32_t>(load<int16_t>(kBlockCount)) & 0xFFFF;
    if (static_cast<int32_t>(newCount) < static_cast<int32_t>(oldCount)) {
        bitfield_store_u16(kBlockCount, kCountField, static_cast<uint32_t>(load<int16_t>(frame[kOldCountSlot])));
    }
    store<uint16_t>(kSettingsCount, static_cast<uint16_t>(load<int16_t>(kBlockCount)));
}

// Asks before a save replaces the section the file already holds.
void ask_overwrite() {
    set(kProbeMode, kModeOverwrite);
    set(kActiveSlot, copy_of(kFoundSlot));
}

// Checksums the block and hands it to the card; probe mode 4 shows the writing message, 7 the failure notice.
void write_block(const GuestFrame& frame) {
    call_game(kChecksumCompute);
    int32_t refused;
    {
        const PushedWords pushed{kIconOffset, frame[kStampSlot], kFileName, kFileComment};
        refused = call_game<int32_t>(kBuildFileHeader, slot(kFoundSlot), kSaveBlock, kFileKind, kSaveBlockBytes);
    }
    set(kProbeMode, kModeWriting);
    if (refused != 0) set(kProbeMode, kModeFailed);
}

// Probe mode 3: the file is read back into the save block, the operation's part is put into it and the block is
// written. A replay or record save asks first when the file already holds one (unless confirmed). The settings
// show message 10 meanwhile.
void write_file(const GuestFrame& frame, const Operation& op) {
    if (op.part() == Part::kSettings) draw_panel(10, signed_slot(kMessageSlot));
    if (call_game<int32_t>(kSlotReady, slot(kFoundSlot)) == 0) {
        set(kProbeMode, kModeFailed);
        return;
    }
    if (call_game<int32_t>(kFileOpen, slot(kFoundSlot), kSaveBlock, kFileName) == 0) return;
    if (block_damaged()) {
        set(kPhase, kPhaseDamaged);
        return;
    }
    set(kMessageSlot, copy_of(kFoundSlot));
    call_game(kReadClockFields, frame[kStampSlot]);
    switch (op.part()) {
        case Part::kSettings: merge_settings(frame); break;
        case Part::kReplay:
            if (load<int8_t>(kOverwriteConfirmed) == 0 && op.code == 6 && load<int8_t>(kReplaySection) != 0) {
                ask_overwrite();
                return;
            }
            copy_words_unrolled(kReplaySection, kReplayBuffer, kReplayBytes);
            set(kReplaySection, kSectionPresent);
            break;
        case Part::kRecord:
            if (load<int8_t>(kOverwriteConfirmed) == 0 && op.code == 8 && load<int8_t>(kRecordSection) != 0) {
                ask_overwrite();
                return;
            }
            copy_bytes(kRecordSection, kRecordBuffer, kRecordBytes);
            set(kRecordSection, kSectionPresent);
            break;
    }
    write_block(frame);
}

// Probe mode 4: message 10 while the file is written. Answer 1 goes on to the saved message, answer 2 to the failure
// notice; while unanswered the panel is closed when the card stops answering or the transfer is over.
void writing_message() {
    const int32_t answer = draw_panel(10, signed_slot(kMessageSlot));
    if (answer == kAnswerOk) {
        set(kMessageSlot, copy_of(kFoundSlot));
        set(kScanIndex, copy_of(kFoundSlot));
        set(kPhase, kPhaseSaved);
        set(kProbeMode, kModeLookUp);
        return;
    }
    if (answer == kAnswerFailed) {
        set(kProbeMode, kModeFailed);
        return;
    }
    if (answer != 0) return;
    close_panel_when_written(kFoundSlot);
}

// Probe mode 7: the failure notice (13 for the writing operations, 12 for the others); A or B ends the operation.
int32_t failure_notice(const Operation& op) {
    draw_panel(op.writes() ? 13 : 12, signed_slot(kFoundSlot));
    if (no_choice() && pressed_a_or_b()) {
        set(kChoice, op.end_request());
        play_answer_sound();
    }
    return transition(kScreenStart);
}

// --- The card phase when the chosen card has no file -------------------------------------------------------------

// Probe modes 0 and 6: message 1, "create a file?", with the status of the card under the cursor. Answer 1 with
// "yes" asks for the file to be created when the status allows it (0 or 2), otherwise shows the failure notice;
// "no", or answer 2, goes back to the card choice. While unanswered, A or B closes the panel.
void create_file_question(ContextPointer context) {
    set(kProbeMode, kModeIdle);
    {
        const PushedWords blocks{kRequiredBlocks};
        call_game<int32_t>(kGetSlotStatus, kFileName, signed_slot(kCursorSlot), kSlotStatus, 1u);
    }
    const int32_t answer = draw_panel(1, signed_slot(kMessageSlot));
    if (answer == kAnswerOk) {
        if (load<int8_t>(kQuestionChoice) == 0) {
            set(kPhase, kPhaseSlotSelect);
        } else if (load<uint8_t>(kSlotStatus) == 2 || load<int8_t>(kSlotStatus) == 0) {
            set(kChoice, kRequestCreateFile);
        } else {
            set(kProbeMode, kModeFailed);
        }
    } else if (answer == kAnswerFailed) {
        set(kPhase, kPhaseSlotSelect);
    } else if (answer == 0) {
        move_question_cursor(context);
        if (no_choice() && pressed_a()) {
            close_panel(kAnswerOk);
            play(kSeConfirm);
        } else if (no_choice() && pressed_b()) {
            close_panel(kAnswerFailed);
            play(kSeCancel);
        }
    }
    transition(kScreenStart);
}

// Probe mode 4: message 10 while the new file is written (to the scan slot). Answer 1 goes on to the created
// message, answer 2 to notice 13.
void creating_message() {
    const int32_t answer = draw_panel(10, signed_slot(kMessageSlot));
    if (answer == kAnswerOk) {
        set(kMessageSlot, copy_of(kFoundSlot));
        set(kPhase, kPhaseCreated);
        set(kProbeMode, kModeLookUp);
        return;
    }
    if (answer == kAnswerFailed) {
        set(kProbeMode, kModeCreateFailed);
        return;
    }
    if (answer != 0) return;
    close_panel_when_written(kScanIndex);
}

// A notice that A or B leaves for the card choice.
void notice_back_to_cards(uint32_t message, uint32_t slotArgument) {
    draw_panel(message, slotArgument);
    if (!pressed_a_or_b()) return;
    set(kPhase, kPhaseSlotSelect);
    play_answer_sound();
}

void new_file_step(ContextPointer context) {
    switch (load<uint8_t>(kProbeMode)) {
        case kModeLookUp:
        case kModeIdle: create_file_question(context); break;
        case kModeWriting: creating_message(); break;
        case kModeFailed: notice_back_to_cards(2, signed_slot(kMessageSlot)); break;
        case kModeCreateFailed: notice_back_to_cards(13, signed_slot(kFoundSlot)); break;
        default: break;
    }
}

// Phase 1. The curtain of screen 6 runs except under the overwrite question. Until a card is chosen the cards
// holding the file are counted and the card choice follows.
int32_t card_step(const GuestFrame& frame, ContextPointer context, const Operation& op) {
    if (load<uint8_t>(kProbeMode) != kModeOverwrite) transition(kScreenStart);
    draw_prompt(kPromptCard, op);
    if (load<int8_t>(kSlotChosen) == 0) {
        call_game<int32_t>(kCountPresent, kFileName, kRequiredBlocks, kSlotStatus);
        set(kPhase, kPhaseSlotSelect);
        return 0;
    }
    if (load<uint8_t>(kMessageSlot) >= static_cast<uint8_t>(kSlotCount)) {
        new_file_step(context);
        return 0;
    }
    switch (load<uint8_t>(kProbeMode)) {
        case kModeLookUp:
        case kModeIdle: look_for_file(op); return 0;
        case kModeOverwrite: return overwrite_question(context);
        case kModeRead: read_file(op); return 0;
        case kModeWrite: write_file(frame, op); return 0;
        case kModeWriting: writing_message(); return 0;
        case kModeFailed: return failure_notice(op);
        default: return 0;
    }
}

// --- The other phases ---------------------------------------------------------------------------------------------

// Phase 0: the start prompt. The replay and record operations go straight to the card phase (the replay ones
// return 2 on that frame). The settings ones wait for A (on to the cards, or for operation 2 the exit request) or
// B (the exit request).
int32_t start_step(const Operation& op) {
    set(kProbeMode, kModeLookUp);
    if (op.part() != Part::kSettings) {
        set(kPhase, kPhaseCard);
        set(kQuestionChoice, 0);
        const int32_t result = op.part() == Part::kReplay ? kResultReplayStarted : 0;
        set(kSlotChosen, 0);
        return result;
    }
    draw_prompt(kPromptStart, op);
    if (pressed_a() && no_choice()) {
        set(kChoice, op.code == 0 || op.code == 1 ? kRequestGoOnFirst : kRequestExit);
        set(kSlotChosen, 0);
        play(kSeConfirm);
    } else if (pressed_b() && no_choice()) {
        set(kChoice, kRequestExit);
        play(kSeCancel);
        set(kSlotChosen, 0);
    }
    return transition(kScreenStart);
}

// A on the card under the cursor. A card holding the file is chosen for the card phase; one without it is chosen
// with no message slot (the card phase then offers to create the file), except for the loads, which show "nothing
// to load". Without a usable card under the cursor, a settings operation reads the found slot, the others end.
void choose_slot(const Operation& op) {
    const bool cardThere =
        load<int8_t>(kCursorSlot) < kSlotCount &&
        (static_cast<uint8_t>(op_shad(1u, signed_slot(kCursorSlot))) & load<uint8_t>(kPresentMask)) != 0;
    if (cardThere) {
        {
            const PushedWords blocks{kRequiredBlocks};
            call_game<int32_t>(kGetSlotStatus, kFileName, signed_slot(kCursorSlot), kSlotStatus, 0u);
        }
        if (load<int8_t>(kSlotStatus) == static_cast<int8_t>(kStatusFound)) {
            set(kSlotChosen, 1);
            set(kMessageSlot, copy_of(kCursorSlot));
            set(kPhase, kPhaseCard);
            set(kProbeMode, kModeIdle);
        } else if (op.loads()) {
            nothing_to_load();
        } else {
            set(kSlotChosen, 1);
            set(kMessageSlot, kNoFileSlot);
            set(kPhase, kPhaseCard);
            set(kProbeMode, kModeIdle);
        }
        return;
    }
    if (op.part() == Part::kSettings) {
        if (start_access(kModeRead)) {
            set(kPhase, kPhaseStart);
            set(kProbeMode, kModeFailed);
        }
    } else {
        set(kChoice, op.end_request());
    }
}

// Phase 10: the card choice. A chooses the card under the cursor, B ends the operation.
int32_t slot_select_step(const Operation& op) {
    call_game(kUpdatePresentBits);
    call_game(kUpdateFlags);
    call_game(kSlotSelectUpdate, kSelectMode);
    if (no_choice()) {
        if (pressed_a()) {
            choose_slot(op);
            play(kSeConfirm);
        } else if (no_choice() && pressed_b()) {
            set(kChoice, op.end_request());
            play(kSeCancel);
        }
    }
    return transition(kScreenStart);
}

// Phase 2: the free-block check of the card under the cursor (screen 5): enough room starts the save of the
// operation's part, otherwise back to the card phase. The curtain's result is not returned.
int32_t free_block_step(const Operation& op) {
    set(kProbeMode, kModeIdle);
    call_game(kSlotSelectUpdate, kSelectMode);
    const uint32_t record = call_game<uint32_t>(kGetSlotRecord, signed_slot(kCursorSlot));
    set(kChoice, load<uint16_t>(record + kRecordFreeBlocks) >= kRequiredBlocks ? op.go_on_request() : kRequestNoRoom);
    transition(kScreenSave);
    return 0;
}

// Phase 8: message 14, nothing to load; A or B returns to the card phase with no card chosen.
int32_t nothing_to_load_step(const Operation& op) {
    set(kProbeMode, kModeFailed);
    draw_prompt(kPromptCard, op);
    draw_panel(14, signed_slot(kMessageSlot));
    if (no_choice() && pressed_a_or_b()) {
        set(kPhase, kPhaseCard);
        set(kSlotChosen, 0);
        play_answer_sound();
    }
    return transition(kScreenStart);
}

// Phases 5, 6 and 7: the saved (message 7), loaded (6) and created (5) messages. A or B names the slot of
// `slotSource` from now on; the settings go on to the last message, the other parts ask for the screens to close.
int32_t done_message_step(const Operation& op, uint32_t message, uint32_t slotSource) {
    set(kProbeMode, kModeShown);
    draw_prompt(kPromptCard, op);
    draw_panel(message, signed_slot(kMessageSlot));
    if (no_choice() && pressed_a_or_b()) {
        set(kMessageSlot, copy_of(slotSource));
        if (op.part() == Part::kSettings) {
            set(kPhase, kPhaseLastMessage);
        } else {
            set(kChoice, op.go_on_request());
        }
        play_answer_sound();
    }
    return transition(kScreenStart);
}

// Phase 11: message 21, the file is damaged; A or B goes back to the card choice. No curtain on this phase.
int32_t damaged_step(const Operation& op) {
    set(kProbeMode, kModeFailed);
    draw_prompt(kPromptCard, op);
    draw_panel(21, signed_slot(kMessageSlot));
    if (pressed_a_or_b()) {
        set(kPhase, kPhaseSlotSelect);
        play_answer_sound();
    }
    return 0;
}

// Phase 13: the panel's last message once more, while the operation's end request is made.
int32_t last_message_step(const Operation& op) {
    draw_prompt(kPromptCard, op);
    draw_panel(signed_slot(kPanelMessage), signed_slot(kMessageSlot));
    set(kChoice, op.end_request());
    return transition(kScreenStart);
}

}  // namespace

// One frame of the screen for `operation` (its low byte, signed). Returns what the frame's phase returns.
int32_t vmu_file_screen_step(uint32_t operation, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const Operation op{static_cast<int8_t>(operation)};
    if (load<uint32_t>(kFrameCounter) == kJingleFrame) call_game(kPlayTrack, kJingleTrack);
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    // The start phase of the replay and record operations draws nothing: it only moves on to the card phase.
    if (load<int8_t>(kPhase) != kPhaseStart || op.part() == Part::kSettings) draw_backdrop();

    switch (load<uint8_t>(kPhase)) {
        case kPhaseStart: return start_step(op);
        case kPhaseCard: return card_step(frame, context, op);
        case kPhaseSlotSelect: return slot_select_step(op);
        case kPhaseFreeBlocks: return free_block_step(op);
        case kPhaseNothingToLoad: return nothing_to_load_step(op);
        case kPhaseLoaded: return done_message_step(op, 6, kFoundSlot);
        case kPhaseCreated: return done_message_step(op, 5, kScanIndex);
        case kPhaseSaved: return done_message_step(op, 7, kScanIndex);
        case kPhaseDamaged: return damaged_step(op);
        case kPhaseLastMessage: return last_message_step(op);
        default: return 0;
    }
}

// vmu_file_screen_entry_step(mode): the first call (counter 0C349F38 at 0) copies the label set byte 0C2DB4B4 into the
// stage byte 0C349F2A, updates that stage's asset slot (table 0C1A191C), sets the screen bytes 0C349F1E = 20 and
// 0C349F1F = 1, counts the call and returns 0; later calls run vmu_file_screen_step(mode + 6), with the mode's low
// byte sign-extended as the original reloads it from its frame, and return its result.
uint32_t vmu_file_screen_entry_step(uint32_t mode) {
    constexpr uint32_t kCounter = 0x0C349F38, kStage = 0x0C349F2A, kLabelSet = 0x0C2DB4B4;
    constexpr uint32_t kStageSlots = 0x0C1A191C, kScreenA = 0x0C349F1E, kScreenB = 0x0C349F1F;
    constexpr uint32_t kSlotUpdate = 0x0C0EC33C;    // asset_slot_update(slot)
    constexpr uint32_t kScreenStep = 0x0C11EEEC;    // vmu_file_screen_step(mode)
    const GuestFrame frame(16);   // r13, r12, pr and the mode byte
    store<uint8_t>(frame[0], static_cast<uint8_t>(mode));
    if (load<uint32_t>(kCounter) != 0)
        return call_game<uint32_t>(kScreenStep, signed_index(load<int8_t>(frame[0])) + 6);
    store<uint8_t>(kStage, load<uint8_t>(kLabelSet));
    call_game(kSlotUpdate, static_cast<uint32_t>(load<uint8_t>(kStageSlots + load<uint8_t>(kStage))));
    store<uint8_t>(kScreenA, 20);
    store<uint8_t>(kScreenB, 1);
    store<uint32_t>(kCounter, load<uint32_t>(kCounter) + 1);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11EEEC, vmu_file_screen_step, game::save::vmu_file_screen_step)
VS2_GAME_FUNCTION(0x0C1202AE, vmu_file_screen_entry_step, game::save::vmu_file_screen_entry_step)
