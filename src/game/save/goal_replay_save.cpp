// The goal replay save screen after a match (save_goal_replay_step), one frame at a time: whether to save the replay
// of the last goal, the memory card to save it on, the goal files already on that card (one may be replaced when the
// card is short of blocks) and the write itself. The phase byte 0C349F24 selects the step and 0C345FA7 is the step's
// mode (also the device state byte the pad code watches). Messages are vmu_draw_panel's: it answers 1..3 once its
// fade has run, 4 while busy and 0 while idle; storing an answer and a fade timer of 10 closes the panel.
//
// Buttons are the context words +68 (pressed this frame) and +60 (held), the side's port in the half selected by
// the side byte (side * 16 bits; side 2 gives a shift by 32, which leaves the mask as it is). A confirm is A pressed
// while none of 0x703 is held, a cancel B pressed while none of 0x705 is held.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kDrawChoiceButtons = 0x0C11B152;   // save_draw_choice_buttons(mode)
constexpr uint32_t kPlaySe = 0x0C11603E;              // snd_play_se_command_2(effect)
constexpr uint32_t kLayerScale = 0x0C122638;          // sprite_layer_get_scale(layer) -> float depth
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;     // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kSideControllerClass = 0x0C085CD8; // side_controller_class(side)
constexpr uint32_t kPackReplay = 0x0C118FD4;          // match_replay_pack_for_save() -> packed bytes
constexpr uint32_t kReleaseSprites = 0x0C1203B0;      // save_release_assets_and_sprites()
constexpr uint32_t kReleasePanels = 0x0C1203E4;       // save_release_assets_and_panels()
constexpr uint32_t kResetMatchVars = 0x0C11904C;      // match_reset_vars(clear)
constexpr uint32_t kMarkUsableSlots = 0x0C11DA0E;     // vmu_mark_usable_slots(mode, blocks)
constexpr uint32_t kSlotSelect = 0x0C11C4F2;          // vmu_slot_select_update(mode)
constexpr uint32_t kDrawPanel = 0x0C11B3D0;           // vmu_draw_panel(message, slot) -> answer / 4 busy / 0
constexpr uint32_t kSlotRecord = 0x0C121F86;          // vmu_get_slot_record(slot) -> record
constexpr uint32_t kEntryScan = 0x0C121FCE;  // save_entry_scan(slot, entries, &count, blocks) -> non-zero: failed
constexpr uint32_t kBlockCrcCheck = 0x0C12213E;  // engine_vmu_block_crc_check(slot, destination, name)
constexpr uint32_t kCopyWords = 0x0C10CDD0;  // mem_copy_words_then_low_bytes(destination, source, bytes)
constexpr uint32_t kDrawTimerDigits = 0x0C11D226;  // save_draw_timer_digits(mode)
constexpr uint32_t kSlotResponds = 0x0C022A12;  // vmu_slot_responds_thunk(slot) -> non-zero when it answers
constexpr uint32_t kFileSystemCall = 0x0C1222BC;  // engine_gd_sys_call_thunk_22eb2(slot, name) -> non-zero: failed
constexpr uint32_t kFileIsOpen = 0x0C1222A4;  // file_is_open(slot)
constexpr uint32_t kReadClock = 0x0C1222CA;  // rtc_read_fields(destination)
constexpr uint32_t kEntryScanStep = 0x0C11DB1C;  // save_entry_scan_step(slot) -> byte
constexpr uint32_t kDrawScanPad = 0x0C11DCF0;  // vmu_draw_scan_pad(destination, slot, step)
constexpr uint32_t kDrawScanStatus = 0x0C11DBB6;  // vmu_draw_scan_status(destination, a, b)
// vmu_build_file_header(slot, file, 1, bytes, [stack] status, pad, clock, grade) -> non-zero: failed
constexpr uint32_t kWriteFile = 0x0C1221C0;

// State of the screen.
constexpr uint32_t kPhase = 0x0C349F24;  // u8, see the phases below
constexpr uint32_t kMode = 0x0C345FA7;  // u8: the phase's mode
constexpr uint32_t kChoice = 0x0C349F21;  // s8: 1 yes (the left choice), 0 no
constexpr uint32_t kFrameCounter = 0x0C349F38;  // u32: frames since the screen opened
constexpr uint32_t kPackedBytes = 0x0C349F40;  // u32: size of the packed replay
constexpr uint32_t kBlocksNeeded = 0x0C349F3C;  // u32: card blocks the file needs, 0 when not saving
constexpr uint32_t kCursorSlot = 0x0C349F20;  // s8: slot under the cursor, >= 8 none
constexpr uint32_t kScanIndex = 0x0C349F25;  // byte: the chosen slot
constexpr uint32_t kActiveSlot = 0x0C345FA8;  // byte: slot of the card operation in progress
constexpr uint32_t kReplayFile = 0x0C345FB0;  // the file image written
constexpr uint32_t kListEntries = 0x0C349E36;  // 16 bytes per goal file on the card: its name first
constexpr uint32_t kListBlocks = 0x0C349ED6;  // s8 per goal file: its blocks
constexpr uint32_t kListGoalTypes = 0x0C349EE0;  // byte per goal file
constexpr uint32_t kListCaptions = 0x0C349EEA;  // halfword per goal file: word +14 of its goal record
constexpr uint32_t kNewCaption = 0x0C349EFE;  // halfword: word +14 of the goal to save
constexpr uint32_t kFileName = 0x0C349F00;  // 12 characters and a terminating zero
constexpr uint32_t kSlotFreeBlocks = 0x0C349F0E;  // s8 per slot: free blocks (slot record +58)
constexpr uint32_t kPanelAnswer = 0x0C349F19, kPanelTimer = 0x0C349F1A;
constexpr uint32_t kFreeBlocksShown = 0x0C349F1C;  // byte
constexpr uint32_t kFileCursor = 0x0C349F22;  // s8: the goal file chosen; the file count for none
constexpr uint32_t kFileCount = 0x0C349F23;  // s8
constexpr uint32_t kEnoughRoom = 0x0C349F28;  // s8: the chosen file's blocks and the free ones are enough
constexpr uint32_t kFirstShown = 0x0C349F29;  // byte: first file of the window of visible rows
constexpr uint32_t kRoomBlocks = 0x0C349F2B;  // s8: free blocks plus those of all goal files
constexpr uint32_t kReplayTimer = 0x0C349F30;  // halfword
constexpr uint32_t kRetries = 0x0C349F32;  // halfword: write status polls
constexpr uint32_t kQuestion = 0x0C349E35;  // u8: 0 none, 1 save, 2 replace a file, 3 replace without room
constexpr uint32_t kCaptionTables = 0x0C135350;  // words indexed by the goal record's bit fields

// The goal records (120 bytes); the files of the card are read into records 13 and up.
constexpr uint32_t kGoalRecord = 0x0C29E1A0;
constexpr uint32_t kGoalRecordBytes = 120;
constexpr uint32_t kFirstFileRecord = 13;
constexpr uint32_t kScoringSide = 10, kScoringSideBits = 1026;  // bit field of the halfword at +10
constexpr uint32_t kPoints = 12, kPointsMask = 4095;  // low 12 bits of the halfword at +12
constexpr uint32_t kCaption = 14;  // halfword
constexpr uint32_t kFields = 16, kFieldA = 5382, kFieldB = 1286;  // bit fields of the word at +16
constexpr uint32_t kFileGoalType = 126;  // byte of a goal file's block

constexpr uint32_t kSlotRecordFreeBlocks = 58;  // u16 of the slot record
constexpr uint32_t kStateSwitchedEnds = 84;  // match state: s8
constexpr uint32_t kCtxPressed = 68, kCtxHeld = 60;
constexpr uint32_t kButtonA = 4, kButtonB = 2, kRight = 128, kLeft = 64;
constexpr uint32_t kConfirmBlockers = 0x703, kCancelBlockers = 0x705;
constexpr uint32_t kSeConfirm = 289, kSeCancel = 290, kSeCursor = 292;
constexpr uint32_t kSlotCount = 8, kNoCardSlot = 9;
constexpr uint32_t kFileNameBytes = 12, kListEntryBytes = 16, kMaxFiles = 10;
constexpr uint32_t kFileHeaderBytes = 640, kBlockShift = 9, kBlockMask = 511;
constexpr uint8_t kPanelClosing = 10;

uint8_t byte(uint32_t address) { return load<uint8_t>(address); }
int8_t signed_byte(uint32_t address) { return load<int8_t>(address); }
void set(uint32_t address, uint32_t value) { store<uint8_t>(address, static_cast<uint8_t>(value)); }
uint32_t slot_argument(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }
int32_t draw_panel(uint32_t message, uint32_t slot) { return call_game<int32_t>(kDrawPanel, message, slot); }
void play(uint32_t effect) { call_game(kPlaySe, effect); }
uint32_t frames() { return load<uint32_t>(kFrameCounter); }
uint32_t goal_record(uint32_t index) { return kGoalRecord + multiply_32(kGoalRecordBytes, index); }

// The file name of goal file `file` (its list entry) into kFileName.
void copy_file_name(int32_t file) {
    for (uint32_t i = 0; i < kFileNameBytes; ++i) {
        store<int8_t>(kFileName + i, load<int8_t>(kListEntries + kListEntryBytes * static_cast<uint32_t>(file) + i));
    }
    set(kFileName + kFileNameBytes, 0);
}

// One frame of the screen; `done` becomes 1 when it closes.
struct Screen {
    ContextPointer context;
    const GuestFrame& frame;
    uint32_t side;
    int32_t done = 0;

    bool button(uint32_t word, uint32_t mask) const {
        return (load<uint32_t>(context.address + word) & logical_shift(mask, side * 16)) != 0;
    }
    bool pressed(uint32_t mask) const { return button(kCtxPressed, mask); }
    bool confirm() const { return pressed(kButtonA) && !button(kCtxHeld, kConfirmBlockers); }
    bool cancel() const { return pressed(kButtonB) && !button(kCtxHeld, kCancelBlockers); }

    // Right chooses no, left yes, with the cursor sound when the choice changes.
    void move_choice() const {
        if (pressed(kRight)) {
            if (signed_byte(kChoice) != 0) play(kSeCursor);
            set(kChoice, 0);
        }
        if (pressed(kLeft)) {
            if (signed_byte(kChoice) == 0) play(kSeCursor);
            set(kChoice, 1);
        }
    }

    // Plays the cancel sound for a cancel, otherwise the confirm sound.
    void play_answer() const { play(cancel() ? kSeCancel : kSeConfirm); }

    void ask_to_save();
    void choose_card();
    void list_files();
    void not_enough_room();
    void choose_file();
    void wait_for_delete();
    void deleted_short_of_room();
    void delete_failed();
    void start_write();
    void wait_for_write();
    void write_failed();
    void written();
};

// Phase 0: the question whether to save the replay (no closes the screen). Yes packs the replay and works out the
// blocks it needs (with a 640-byte header, in 512-byte blocks rounded up) before the card choice. Buttons count only
// after 30 frames.
void Screen::ask_to_save() {
    constexpr uint32_t kQuestionButtons = 2;
    constexpr uint32_t kFramesBeforeButtons = 30;
    set(kMode, 1);
    call_game(kDrawChoiceButtons, kQuestionButtons);
    move_choice();
    if (frames() > kFramesBeforeButtons && confirm()) {
        if (signed_byte(kChoice) != 0) {
            const uint32_t packed = call_game<uint32_t>(kPackReplay);
            store<uint32_t>(kPackedBytes, packed);
            store<uint32_t>(kBlocksNeeded, packed + kFileHeaderBytes);
            const uint32_t bytes = load<uint32_t>(kBlocksNeeded);
            store<uint32_t>(kBlocksNeeded,
                            (bytes & kBlockMask) != 0 ? (bytes >> kBlockShift) + 1 : bytes >> kBlockShift);
            set(kPhase, 2);
            call_game(kReleaseSprites);
            set(kChoice, 0);
            set(kCursorSlot, kNoCardSlot);
        } else {
            set(kMode, 0);
            store<uint32_t>(kBlocksNeeded, 0);
            done = 1;
        }
        play(kSeConfirm);
        return;
    }
    if (!(frames() > kFramesBeforeButtons) || !cancel()) return;
    set(kMode, 0);
    play(kSeCancel);
    done = 1;
}

// Phase 2: the card choice (vmu_slot_select_update). Without a card for 100 frames, message 20 asks whether to give
// up saving (yes closes the screen, no starts the wait again).
void Screen::choose_card() {
    constexpr uint32_t kSaveMode = 3;
    constexpr uint32_t kNoCardFrames = 100;
    constexpr uint32_t kMessageNoCard = 20;
    set(kMode, 6);
    call_game(kMarkUsableSlots, kSaveMode, load<uint32_t>(kBlocksNeeded));
    call_game(kSlotSelect, kSaveMode);
    if (signed_byte(kCursorSlot) >= static_cast<int32_t>(kSlotCount) && frames() >= kNoCardFrames) {
        draw_panel(kMessageNoCard, slot_argument(kCursorSlot));
        move_choice();
        if (confirm()) {
            if (signed_byte(kChoice) != 0) {
                set(kMode, 0);
                done = 1;
            } else {
                store<uint32_t>(kFrameCounter, 0);
            }
            play(kSeConfirm);
            return;
        }
        if (!cancel()) return;
        store<uint32_t>(kFrameCounter, 0);
        play(kSeCancel);
        return;
    }
    if (confirm()) {
        set(kPhase, 3);
        play(kSeConfirm);
        return;
    }
    if (!cancel()) return;
    set(kMode, 0);
    play(kSeCancel);
    done = 1;
}

// Phase 3: reads the goal files of the chosen card. Clears records 13..22, waits for the slot record to be filled
// in, lists the files (save_entry_scan; a failure goes to phase 5) and reads each one's block into its goal record,
// noting its goal type and caption and adding its blocks to the room. Phase 4 follows when the free blocks and
// those of the goal files are enough, phase 12 otherwise.
void Screen::list_files() {
    constexpr uint32_t kSlotRecordWait = 0x0C120956;  // the original's polling loop
    set(kMode, 6);
    if (signed_byte(kCursorSlot) >= static_cast<int32_t>(kSlotCount)) {
        set(kMode, 0);
        done = 1;
        return;
    }
    set(kScanIndex, static_cast<uint8_t>(signed_byte(kCursorSlot)));
    const uint32_t record = call_game<uint32_t>(kSlotRecord, static_cast<uint32_t>(byte(kScanIndex)));
    set(kFileCount, 0);
    set(kFirstShown, 0);
    set(kRoomBlocks, 0);
    for (uint32_t file = 0; file < kMaxFiles; ++file) store<uint16_t>(goal_record(file + kFirstFileRecord), 0);
    while (load<uint16_t>(record) == 0) loop_back_edge(kSlotRecordWait);
    if (call_game<uint32_t>(kEntryScan, static_cast<uint32_t>(byte(kScanIndex)), kListEntries, kFileCount,
                            kListBlocks) != 0) {
        set(kPhase, 5);
        return;
    }
    const uint32_t block = frame[4];
    for (int32_t file = 0; file < signed_byte(kFileCount); ++file) {
        const uint32_t index = static_cast<uint32_t>(file);
        copy_file_name(file);
        call_game(kBlockCrcCheck, static_cast<uint32_t>(byte(kScanIndex)), block, kFileName);
        call_game(kCopyWords, goal_record(index + kFirstFileRecord), block, kGoalRecordBytes);
        store<int8_t>(kListGoalTypes + index, load<int8_t>(block + kFileGoalType));
        store<int16_t>(kListCaptions + 2 * index, load<int16_t>(goal_record(index + kFirstFileRecord) + kCaption));
        store<int8_t>(kRoomBlocks, static_cast<int8_t>(signed_byte(kRoomBlocks) + signed_byte(kListBlocks + index)));
    }
    const uint8_t room =
        static_cast<uint8_t>(signed_byte(kRoomBlocks) + signed_byte(kSlotFreeBlocks + byte(kScanIndex)));
    set(kRoomBlocks, room);
    if (room >= load<uint32_t>(kBlocksNeeded)) {
        set(kPhase, 4);
        set(kMode, 6);
    } else {
        set(kPhase, 12);
    }
    store<uint16_t>(kNewCaption, load<uint16_t>(kGoalRecord + kCaption));
    set(kFileCursor, 0);
    store<uint16_t>(kReplayTimer, 0);
}

// Phase 12: message 20 again, the card is short of room: yes closes the screen, no and cancel go back to the card
// choice.
void Screen::not_enough_room() {
    constexpr uint32_t kMessageNoRoom = 20;
    draw_panel(kMessageNoRoom, slot_argument(kCursorSlot));
    move_choice();
    if (confirm()) {
        if (signed_byte(kChoice) != 0) {
            set(kMode, 0);
            done = 1;
        } else {
            set(kPhase, 2);
        }
        play(kSeConfirm);
        return;
    }
    if (!cancel()) return;
    set(kPhase, 2);
    play(kSeCancel);
}

// Phase 4, modes 0 and 6: the goal file list of the card. While no question is open, confirm picks the file under
// the cursor (question 1: the new file, the cursor past the last file; 2: replacing a file with room enough; 3:
// without), cancel goes back to the card choice; without files and without room either button does. Question 1
// starts the write (phase 1); questions 2 and 3 ask with messages 18 / 19 whether to delete the chosen file.
void Screen::choose_file() {
    constexpr uint32_t kDeleteButtons = 3;
    constexpr uint32_t kMessageReplace = 18, kMessageReplaceShort = 19;
    set(kMode, 6);
    const uint32_t record = call_game<uint32_t>(kSlotRecord, static_cast<uint32_t>(byte(kScanIndex)));
    uint32_t fileBlocks = 0;
    if (signed_byte(kFileCursor) != signed_byte(kFileCount)) {
        fileBlocks = static_cast<uint32_t>(
            static_cast<int32_t>(load<int8_t>(kListBlocks + signed_index(signed_byte(kFileCursor)))));
    }
    const uint32_t room = load<uint16_t>(record + kSlotRecordFreeBlocks) + fileBlocks;
    call_game(kDrawTimerDigits, 3u);
    set(kFreeBlocksShown, byte(record + kSlotRecordFreeBlocks));
    set(kEnoughRoom, room >= load<uint32_t>(kBlocksNeeded) ? 1 : 0);
    if (call_game<uint32_t>(kSlotResponds, static_cast<uint32_t>(byte(kScanIndex))) == 0) {
        set(kQuestion, 0);
        store<uint16_t>(kRetries, 0);
        set(kPhase, 2);
        set(kMode, 1);
    }

    if (byte(kQuestion) == 0) {
        if (signed_byte(kEnoughRoom) == 0 && signed_byte(kFileCount) == 0) {
            if (!confirm() && !cancel()) return;
            set(kPhase, 2);
            set(kMode, 1);
            play_answer();
            return;
        }
        if (confirm()) {
            if (signed_byte(kFileCount) == signed_byte(kFileCursor)) {
                set(kQuestion, 1);
            } else if (signed_byte(kEnoughRoom) != 0) {
                set(kQuestion, 2);
            } else {
                set(kQuestion, 3);
            }
            play(kSeConfirm);
            return;
        }
        if (!cancel()) return;
        set(kPhase, 2);
        set(kMode, 1);
        play(kSeCancel);
        return;
    }
    if (byte(kQuestion) == 1) {
        set(kPhase, 1);
        set(kMode, 1);
        return;
    }

    call_game(kDrawChoiceButtons, kDeleteButtons);
    move_choice();
    draw_panel(byte(kQuestion) == 2 ? kMessageReplace : kMessageReplaceShort, slot_argument(kScanIndex));
    if (signed_byte(kChoice) != 0 && confirm()) {
        set(kMode, 5);
        set(kActiveSlot, byte(kScanIndex));
        copy_file_name(signed_byte(kFileCursor));
        // The original keeps the call's result as its own until the sound below, then clears it again.
        if (call_game<uint32_t>(kFileSystemCall, static_cast<uint32_t>(byte(kScanIndex)), kFileName) != 0) {
            set(kMode, 10);
        }
        play(kSeConfirm);
    }
    if (signed_byte(kChoice) == 0 && confirm()) {
        set(kQuestion, 0);
        play(kSeCancel);
        return;
    }
    if (confirm() || !cancel()) return;
    set(kQuestion, 0);
    play(kSeCancel);
}

// Phase 4, mode 5: message 11 while the file is deleted. Done: the slot's free blocks are read again and the write
// starts (phase 1), or with too little room message 8 follows (mode 7); failed: message 17 (mode 10). While the panel
// is idle a card that stopped answering closes it with answer 2, a closed file with answer 1.
void Screen::wait_for_delete() {
    constexpr uint32_t kMessageDeleting = 11;
    call_game(kDrawTimerDigits, 3u);
    const int32_t answer = draw_panel(kMessageDeleting, slot_argument(kScanIndex));
    if (answer == 1) {
        const uint32_t record = call_game<uint32_t>(kSlotRecord, static_cast<uint32_t>(byte(kScanIndex)));
        store<int8_t>(kSlotFreeBlocks + byte(kScanIndex), load<int8_t>(record + kSlotRecordFreeBlocks));
        if (signed_byte(kEnoughRoom) != 0) {
            set(kMode, 1);
            set(kPhase, 1);
            set(kChoice, 0);
        } else {
            set(kMode, 7);
        }
        return;
    }
    if (answer == 2) {
        set(kMode, 10);
        return;
    }
    if (answer != 0) return;
    if (call_game<uint32_t>(kSlotResponds, static_cast<uint32_t>(byte(kScanIndex))) == 0) {
        set(kPanelAnswer, 2);
        set(kPanelTimer, kPanelClosing);
        return;
    }
    if (call_game<uint32_t>(kFileIsOpen, static_cast<uint32_t>(byte(kScanIndex))) == 0) return;
    set(kPanelAnswer, 1);
    set(kPanelTimer, kPanelClosing);
}

// Phase 4, mode 7: message 8, the card is still short of room; a button goes back to reading the files (phase 3).
void Screen::deleted_short_of_room() {
    constexpr uint32_t kMessageShort = 8;
    draw_panel(kMessageShort, slot_argument(kScanIndex));
    call_game(kDrawTimerDigits, 3u);
    if (!confirm() && !cancel()) return;
    set(kPhase, 3);
    set(kMode, 6);
    set(kQuestion, 0);
    play_answer();
}

// Phase 4, mode 10: message 17, the delete failed; a button goes back to the question (phase 0).
void Screen::delete_failed() {
    constexpr uint32_t kMessageDeleteFailed = 17;
    draw_panel(kMessageDeleteFailed, slot_argument(kScanIndex));
    if (!confirm() && !cancel()) return;
    set(kMode, 1);
    set(kPhase, 0);
    play_answer();
}

// Phase 1, modes 0, 1 and 6: message 10 and the write of the file: the clock, the scan step, the pad and status
// pictures of the file's icon and the goal's grade by its points (below 100, 300, 600 or more) go into the header
// (vmu_build_file_header, with four stack arguments). A failure shows message 16 (mode 9).
void Screen::start_write() {
    constexpr uint32_t kMessageWriting = 10;
    constexpr uint32_t kClock = 152, kPad = 176, kStatus = 188;  // frame buffers handed to the header
    constexpr int32_t kGradeLimits[] = {100, 300, 600};
    draw_panel(kMessageWriting, slot_argument(kScanIndex));
    set(kMode, 4);
    set(kActiveSlot, byte(kScanIndex));
    call_game(kReadClock, frame[kClock]);
    const int8_t step = static_cast<int8_t>(call_game<uint32_t>(kEntryScanStep, slot_argument(kScanIndex)));
    if (byte(kQuestion) == 2) set(kFileCount, static_cast<uint8_t>(signed_byte(kFileCount) + 1));
    call_game(kDrawScanPad, frame[kPad], slot_argument(kScanIndex), static_cast<uint32_t>(static_cast<int32_t>(step)));
    const uint32_t b = load<uint32_t>(kCaptionTables + 4 * bitfield_extract_u32(kGoalRecord + kFields, kFieldA));
    const uint32_t a = load<uint32_t>(kCaptionTables + 4 * bitfield_extract_u32(kGoalRecord + kFields, kFieldB));
    call_game(kDrawScanStatus, frame[kStatus], a, b);
    const auto points = [] {
        return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kGoalRecord + kPoints))) &
                                    kPointsMask);
    };
    int8_t grade = 0;
    while (grade < 3 && points() >= kGradeLimits[grade]) ++grade;
    int32_t failed;
    {
        PushedWords arguments{static_cast<uint32_t>(static_cast<int32_t>(grade)), frame[kClock], frame[kPad],
                              frame[kStatus]};
        failed = call_game<int32_t>(kWriteFile, static_cast<uint32_t>(byte(kScanIndex)), kReplayFile, 1u,
                                    load<uint32_t>(kPackedBytes));
    }
    if (failed != 0) set(kMode, 9);
    set(kChoice, 0);
}

// Phase 1, mode 4: message 10 until the write is done (phase 5) or failed (mode 9); while the panel is idle the
// slot's free blocks are read again and the card is polled as in wait_for_delete.
void Screen::wait_for_write() {
    constexpr uint32_t kMessageWriting = 10;
    const int32_t answer = draw_panel(kMessageWriting, slot_argument(kScanIndex));
    if (answer == 1) {
        set(kPhase, 5);
        return;
    }
    if (answer == 2) {
        set(kMode, 9);
        return;
    }
    if (answer != 0) return;
    const uint32_t record = call_game<uint32_t>(kSlotRecord, static_cast<uint32_t>(byte(kScanIndex)));
    store<int8_t>(kSlotFreeBlocks + byte(kScanIndex), load<int8_t>(record + kSlotRecordFreeBlocks));
    store<uint16_t>(kRetries, static_cast<uint16_t>(load<uint16_t>(kRetries) + 1));
    if (call_game<uint32_t>(kSlotResponds, static_cast<uint32_t>(byte(kScanIndex))) == 0) {
        set(kPanelAnswer, 2);
        set(kPanelTimer, kPanelClosing);
        return;
    }
    if (call_game<uint32_t>(kFileIsOpen, static_cast<uint32_t>(byte(kScanIndex))) == 0) return;
    set(kPanelAnswer, 1);
    set(kPanelTimer, kPanelClosing);
}

// Phase 1, mode 9: message 16, the write failed; a button goes back to the card choice.
void Screen::write_failed() {
    constexpr uint32_t kMessageWriteFailed = 16;
    draw_panel(kMessageWriteFailed, slot_argument(kScanIndex));
    if (!confirm() && !cancel()) return;
    set(kQuestion, 0);
    store<uint16_t>(kRetries, 0);
    set(kPhase, 2);
    set(kMode, 1);
    play_answer();
}

// Phase 5: message 7, the file is saved (or the card's files could not be listed); a button closes the screen.
void Screen::written() {
    constexpr uint32_t kMessageSaved = 7;
    store<uint16_t>(kRetries, 0);
    draw_panel(kMessageSaved, slot_argument(kScanIndex));
    call_game(kDrawTimerDigits, 3u);
    set(kMode, 12);
    if (!confirm() && !cancel()) return;
    play_answer();
    done = 1;
}

}  // namespace

// save_goal_replay_step @0C120454: one frame of the goal replay save screen (see the top of the file). The side
// whose buttons count is the last goal's scoring side, flipped while the teams play on switched ends (2 when the
// field holds 3). From phase 1 on the screen is dimmed (sprite 17856 over it at half opacity). Answers 1 on the frame
// the screen closes, after releasing the save screen's assets (when a file was to be saved) and resetting the match
// variables. MACL is saved and restored around the products.
int32_t save_goal_replay_step(ContextPointer context) {
    constexpr uint32_t kDim = 17856;
    constexpr float kDimX = -1.0f, kDimY = 0.0f, kDimWidth = 82.0f, kDimHeight = 62.0f, kDimAlpha = 0.5f;
    constexpr float kDimDepth = 0x1.e66666p-1f;  // 0.95 (0x3F733333)
    constexpr uint32_t kLastSide = 2;
    const SavedMacl savedMacl;
    GuestFrame frame(228);  // pr, MACL and 220 bytes of locals (a block buffer at +4, the header's at +152)

    const uint32_t switchedEnds = static_cast<uint32_t>(
        static_cast<int32_t>(load<int8_t>(match::MatchContext(context).match_state() + kStateSwitchedEnds)));
    uint8_t side =
        static_cast<uint8_t>(bitfield_extract_s16(kGoalRecord + kScoringSide, kScoringSideBits) ^ switchedEnds);
    store<uint32_t>(kFrameCounter, frames() + 1);
    if (bitfield_extract_s16(kGoalRecord + kScoringSide, kScoringSideBits) > kLastSide) side = kLastSide;
    if (signed_byte(kPhase) != 0) {
        const float depth = call_game<float>(kLayerScale, 0u) * kDimDepth;
        call_game(kDrawSpriteAlpha, kDim, kDimX, kDimY, kDimWidth, kDimHeight, depth, kDimAlpha);
    }
    call_game(kSideControllerClass, static_cast<uint32_t>(side));

    Screen screen{context, frame, side};
    switch (byte(kPhase)) {
        case 0: screen.ask_to_save(); break;
        case 2: screen.choose_card(); break;
        case 3: screen.list_files(); break;
        case 12: screen.not_enough_room(); break;
        case 4:
            switch (byte(kMode)) {
                case 0:
                case 6: screen.choose_file(); break;
                case 5: screen.wait_for_delete(); break;
                case 7: screen.deleted_short_of_room(); break;
                case 10: screen.delete_failed(); break;
                default: break;
            }
            break;
        case 1:
            call_game(kDrawTimerDigits, 3u);
            switch (byte(kMode)) {
                case 0:
                case 1:
                case 6: screen.start_write(); break;
                case 4: screen.wait_for_write(); break;
                case 9: screen.write_failed(); break;
                default: break;
            }
            break;
        case 5: screen.written(); break;
        default: break;
    }

    if (screen.done != 0) {
        if (load<uint32_t>(kBlocksNeeded) != 0) call_game(kReleasePanels);
        call_game(kResetMatchVars, 0u);
    }
    return screen.done;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C120454, save_goal_replay_step, game::save::save_goal_replay_step)
