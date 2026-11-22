// Booting the sound CPU (ARM7) and managing the sample banks it plays from sound RAM.
//
// The SH-4 talks to the driver through words in sound RAM (0xA0800000, seen uncached): a mode word, the ready flag,
// a block-move request (source, destination, length) and a transfer handshake. Every wait polls a sound RAM word or
// the command ring a bounded number of times; between two attempts the original passes its loop back-edge, which is
// mirrored here so that interrupts and the driver's own time advance at the same points.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

// AICA registers (P2 addresses).
constexpr uint32_t kArmReset = 0xA0702C00;            // ARMRST: bit 0 holds the ARM7 in reset
constexpr uint32_t kArmResetKeep = 0xFFFE;            // the original keeps only bits 1..15 when it rewrites ARMRST
constexpr uint32_t kArmResetHold = 1;
constexpr uint32_t kMemoryConfig = 0xA0702800;        // master volume / MEM8MB: receives the RAM size mode
constexpr uint32_t kSoundInterruptEnable = 0xA070289C;  // SCIEB
constexpr uint32_t kSoundInterruptKeep = 0x7F7;       // clears enable bit 3 (and the unused high bits)

// The driver's words in sound RAM.
constexpr uint32_t kSoundRam = 0xA0800000;
constexpr uint32_t kDriverCommandArea = 0xA0800010;   // the driver's command area (image word +128 is an offset)
constexpr uint32_t kDriverMode = 0xA0800050;          // RAM size mode, as written to kMemoryConfig
constexpr uint32_t kDriverReady = 0xA080005C;         // nonzero once the driver runs
constexpr uint32_t kSlotMirrorLow = 0xA0800060;       // slot values 0..7
constexpr uint32_t kSlotMirrorHigh = 0xA0800500;      // slot values 8..11
constexpr uint32_t kMoveSource = 0xA0800090;          // block move: ARM address of the data
constexpr uint32_t kMoveDestination = 0xA0800094;     // block move: ARM address it goes to
constexpr uint32_t kMoveLength = 0xA0800098;          // block move: byte count; also the driver's busy word
constexpr uint32_t kTransferRequest = 0xA08000B0;     // 1 while the SH-4 asks the driver to take new data
constexpr uint32_t kTransferAnswer = 0xA08000B4;      // the driver's answer to the transfer handshake
constexpr uint32_t kRingStart = 0xA0800400;
constexpr uint32_t kArmAddressBias = 0x5F800000;      // turns a P2 sound RAM address into the ARM's own (0-based)

// Commands for the command ring.
constexpr uint32_t kMoveCommand = 0x002000A0;         // run the block move set up in kMoveSource..kMoveLength
constexpr uint32_t kTransferCommand = 0x18A0;         // queued before the sample banks are rearranged

// The driver image (a DTPK-style header followed by the ARM code).
constexpr uint32_t kImageCodeBytes = 84;              // word: bytes of ARM code copied to sound RAM
constexpr uint32_t kImageCommandOffset = 128;         // word: offset added to kDriverCommandArea
constexpr uint32_t kImageTableOffset = 132;           // word: offset of the driver's table in sound RAM
constexpr uint32_t kImageSize = 196;                  // word: size of the image
constexpr uint32_t kImageFreeOffset = 200;            // word: first free sound RAM byte after the driver
constexpr uint32_t kMinimumImageSize = 1760;

constexpr uint32_t kRamMode2Mb = 0;                   // the two accepted RAM size modes (MEM8MB clear / set)
constexpr uint32_t kRamMode8Mb = 512;
constexpr uint32_t kRamBytes2Mb = 0x00200000;
constexpr uint32_t kRamBytes8Mb = 0x00800000;

// SH-4 side state of the sound driver.
constexpr uint32_t kRingLock = 0x0C1B1738;
constexpr uint32_t kRingWritePointer = 0x0C1B173C;
constexpr uint32_t kFreeSoundRam = 0x0C1B1740;        // first sound RAM byte after the driver
constexpr uint32_t kDefaultPosition = 0x0C1B1744;     // where the first sample bank goes
constexpr uint32_t kCommandArea = 0x0C1B1748;
constexpr uint32_t kRamBytes = 0x0C1B174C;            // size of sound RAM for the selected mode
constexpr uint32_t kTotalBytes = 0x0C1B1750;          // summed bytes of the assigned sample banks
constexpr uint32_t kSlotsLocked = 0x0C1B1758;
constexpr uint32_t kImageSizeCopy = 0x0C1B1774;
constexpr uint32_t kVoiceTable = 0x0C1B1778;          // 8 voice records of 24 bytes
constexpr uint32_t kVoiceCount = 8, kVoiceRecordBytes = 24;
constexpr uint32_t kSlotTable = 0x0C1B1838;           // 12 slot records of 12 bytes: value, position, byte count
constexpr uint32_t kSlotCount = 12, kSlotRecordBytes = 12;
constexpr uint32_t kSlotByteCount = 0x0C1B1840;       // the byte-count word of slot record 0
constexpr uint32_t kRecordOffsetMask = 0xFF;          // the original keeps record offsets to 8 bits
constexpr uint32_t kFree = 0xFFFFFFFF;
constexpr uint32_t kMirrorWords = 8;

// Called functions.
constexpr uint32_t kPollBusy = 0x0C02E0B4;            // snd_poll_busy() -> 1 while kMoveLength is nonzero
constexpr uint32_t kCheckSlotHeader = 0x0C02E0C6;     // snd_check_slot_header(bank, slot) -> 0 or an error
constexpr uint32_t kSlotAssign = 0x0C02E15C;          // snd_slot_assign(slot, value, bytes, &later) -> position
constexpr uint32_t kSlotStatus = 0x0C02E23A;          // snd_slot_status(slot) -> 0 or an error
constexpr uint32_t kSlotRelease = 0x0C02E274;         // snd_slot_release(slot, bytes, &later) -> old position
constexpr uint32_t kQueueCommand = 0x0C02EC34;        // snd_queue_command(command) -> 0 when queued
constexpr uint32_t kRangeCommand = 0x0C02E060;        // snd_aica_range_command(source, destination, bytes)

// Bank header fields.
constexpr uint32_t kBankValue = 4;                    // word stored as the slot's value
constexpr uint32_t kBankBytes = 8;                    // word: bytes of the whole bank

constexpr int32_t kPollLimit = 0x00400000;            // attempts at a handshake or a queue command
constexpr int32_t kBusyPollLimit = 0x01000000;        // attempts while the driver moves a block
constexpr int32_t kOk = 0;
constexpr int32_t kTimedOut = -256;
constexpr int32_t kImageTooSmall = -1;
constexpr int32_t kBadRamMode = -2;

constexpr uint32_t kRangeFrameBytes = 16;             // r12..r14 and the return address
constexpr uint32_t kUploadFrameBytes = 40;            // r8..r14, the return address and two locals
constexpr uint32_t kUnloadFrameBytes = 32;            // r9..r14, the return address and one local

// Tries `attempt` up to `limit` times and tells whether it succeeded. The original's loop head is `loopHead`; its
// back-edge (a safe point) is passed after every failed attempt except the last.
template <typename Attempt>
bool poll(uint32_t loopHead, int32_t limit, Attempt attempt) {
    for (int32_t attempts = 0;;) {
        if (attempt()) return true;
        if (++attempts >= limit) return false;
        loop_back_edge(loopHead);
    }
}

bool queue_until_accepted(uint32_t loopHead, uint32_t command) {
    return poll(loopHead, kPollLimit, [command] { return call_game<int32_t>(kQueueCommand, command) == 0; });
}

bool word_becomes_nonzero(uint32_t loopHead, uint32_t address) {
    return poll(loopHead, kPollLimit, [address] { return load<uint32_t>(address) != 0; });
}

bool word_becomes_zero(uint32_t loopHead, uint32_t address) {
    return poll(loopHead, kPollLimit, [address] { return load<uint32_t>(address) == 0; });
}

bool driver_finishes_move(uint32_t loopHead) {
    return poll(loopHead, kBusyPollLimit, [] { return call_game<int32_t>(kPollBusy) == 0; });
}

// Rewrites ARMRST with the reset bit set (the original keeps only the low 16 bits of the rest).
void hold_arm_in_reset() { store<uint32_t>(kArmReset, (load<uint32_t>(kArmReset) & kArmResetKeep) | kArmResetHold); }

uint32_t record_offset(uint32_t index, uint32_t recordBytes) { return (index * recordBytes) & kRecordOffsetMask; }

}  // namespace

// Asks the driver to move `bytes` bytes of sound RAM from `source` to `destination` (both P2 addresses, handed over
// as ARM addresses). Waits until the length word reads back nonzero, then queues the move command; 0 once queued,
// -256 when either step times out.
int32_t aica_range_command(uint32_t source, uint32_t destination, uint32_t bytes) {
    GuestFrame frame(kRangeFrameBytes);
    store<uint32_t>(kMoveSource, source + kArmAddressBias);
    store<uint32_t>(kMoveDestination, destination + kArmAddressBias);
    store<uint32_t>(kMoveLength, bytes);
    if (!word_becomes_nonzero(0x0C02E080, kMoveLength)) return kTimedOut;
    if (!queue_until_accepted(0x0C02E094, kMoveCommand)) return kTimedOut;
    return kOk;
}

// Boots the ARM7 sound driver from `image` for RAM size mode `ramMode` (0: 2 MB, 512: 8 MB): the ARM is held in
// reset while its code is copied to the start of sound RAM and the slot mirrors are cleared, then released. The
// SH-4 side state (slots, voices, ring, sizes) is reset, and the driver's ready flag is awaited. Returns 0, -1 for an
// image under 1760 bytes, -2 for an unknown mode or -256 when the driver never reports ready.
int32_t driver_boot(uint32_t image, uint32_t ramMode) {
    const uint32_t imageSize = load<uint32_t>(image + kImageSize);
    store<uint32_t>(kImageSizeCopy, imageSize);
    if (imageSize < kMinimumImageSize) return kImageTooSmall;
    if (ramMode == kRamMode2Mb) {
        store<uint32_t>(kRamBytes, kRamBytes2Mb);
    } else if (ramMode == kRamMode8Mb) {
        store<uint32_t>(kRamBytes, kRamBytes8Mb);
    } else {
        return kBadRamMode;
    }

    hold_arm_in_reset();
    store<uint32_t>(kMemoryConfig, ramMode);
    hold_arm_in_reset();

    const uint32_t codeWords = load<uint32_t>(image + kImageCodeBytes) >> 2;
    if (codeWords != 0) {
        uint32_t source = image, destination = kSoundRam;
        for (uint32_t copied = 0;;) {
            store<uint32_t>(destination, load<uint32_t>(source));
            source += 4;
            ++copied;
            destination += 4;
            if (copied >= codeWords) break;
            loop_back_edge(0x0C02E38C);
        }
    }
    store<uint32_t>(kDriverMode, ramMode);

    // These loops enter at their test, so the back-edge comes before every word.
    for (uint32_t left = kMirrorWords, word = kSlotMirrorLow; left != 0; --left, word += 4) {
        loop_back_edge(0x0C02E3A6);
        store<uint32_t>(word, kFree);
    }
    for (uint32_t left = kMirrorWords, word = kSlotMirrorHigh; left != 0; --left, word += 4) {
        loop_back_edge(0x0C02E3B6);
        store<uint32_t>(word, kFree);
    }
    store<uint32_t>(kArmReset, load<uint32_t>(kArmReset) & kArmResetKeep);   // let the ARM run

    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        loop_back_edge(0x0C02E3CE);
        const uint32_t record = record_offset(slot, kSlotRecordBytes) + kSlotTable;
        store<uint32_t>(record, kFree);
        store<uint32_t>(record + 4, 0);
        store<uint32_t>(record + 8, 0);
    }
    for (uint32_t voice = 0; voice < kVoiceCount; ++voice) {
        loop_back_edge(0x0C02E428);
        const uint32_t record = record_offset(voice, kVoiceRecordBytes) + kVoiceTable;
        store<uint8_t>(record, static_cast<uint8_t>(kFree));
        store<uint8_t>(record + 1, 0);
        store<uint32_t>(record + 8, kFree);
        store<uint32_t>(record + 4, kFree);
    }

    store<uint32_t>(kDefaultPosition, load<uint32_t>(image + kImageTableOffset) + kSoundRam);
    store<uint32_t>(kCommandArea, load<uint32_t>(image + kImageCommandOffset) + kDriverCommandArea);
    store<uint32_t>(kFreeSoundRam, kSoundRam + load<uint32_t>(image + kImageFreeOffset));
    store<uint32_t>(kRingWritePointer, kRingStart);
    store<uint32_t>(kTotalBytes, 0);
    store<uint32_t>(kSlotsLocked, 0);
    store<uint32_t>(kRingLock, 0);

    // The ready poll compares unsigned, which the shared helper's signed count matches below its limit.
    if (!word_becomes_nonzero(0x0C02E486, kDriverReady)) return kTimedOut;
    store<uint32_t>(kSoundInterruptEnable, load<uint32_t>(kSoundInterruptEnable) & kSoundInterruptKeep);
    return kOk;
}

// Loads sample bank `bank` (a DTPK header followed by its data) into slot `slot`: the slot is claimed, which places
// the bank and moves the later banks up by its size; the driver is told (transfer command, handshake), the later
// banks are moved in sound RAM when there are any, the bank's words are copied to its position, and the transfer
// handshake completes. Returns 0, the header check's error, the block move's error or -256 on a time-out (the
// last one leaves the transfer request set).
int32_t slot_upload(uint32_t bank, uint32_t slot) {
    GuestFrame frame(kUploadFrameBytes);
    const uint32_t laterBytesWord = frame[0];   // written by snd_slot_assign
    store<uint32_t>(frame[4], slot);
    const int32_t check = call_game<int32_t>(kCheckSlotHeader, bank, slot);
    if (check != 0) return check;

    const uint32_t bankBytes = load<uint32_t>(bank + kBankBytes);
    const uint32_t position = call_game<uint32_t>(kSlotAssign, load<uint32_t>(frame[4]),
                                                  load<uint32_t>(bank + kBankValue), bankBytes, laterBytesWord);
    if (!queue_until_accepted(0x0C02E4E4, kTransferCommand)) return kTimedOut;
    if (!word_becomes_nonzero(0x0C02E4FA, kTransferAnswer)) return kTimedOut;
    if (load<uint32_t>(laterBytesWord) != 0) {
        const int32_t moved =
            call_game<int32_t>(kRangeCommand, position, position + bankBytes, load<uint32_t>(laterBytesWord));
        if (moved != 0) return moved;
        if (!driver_finishes_move(0x0C02E566)) return kTimedOut;
    }

    const uint32_t words = bankBytes >> 2;
    if (words != 0) {
        uint32_t source = bank, destination = position;
        for (uint32_t copied = 0;;) {
            store<uint32_t>(destination, load<uint32_t>(source));
            source += 4;
            ++copied;
            destination += 4;
            if (copied >= words) break;
            loop_back_edge(0x0C02E588);
        }
    }
    store<uint32_t>(kTransferRequest, 1);
    if (!word_becomes_zero(0x0C02E59C, kTransferAnswer)) return kTimedOut;
    store<uint32_t>(kTransferRequest, 0);
    return kOk;
}

// Frees slot `slot`: the slot is released, which moves the later banks down by its size; the driver is told, the
// later banks are moved down in sound RAM when there are any, and the transfer handshake runs (no data to copy).
// Returns 0, the slot's status error, the block move's error or -256 on a time-out.
int32_t slot_unload(uint32_t slot) {
    GuestFrame frame(kUnloadFrameBytes);
    const uint32_t laterBytesWord = frame[0];   // written by snd_slot_release
    const int32_t status = call_game<int32_t>(kSlotStatus, slot);
    if (status != 0) return status;

    const uint32_t bankBytes = load<uint32_t>(kSlotByteCount + record_offset(slot, kSlotRecordBytes));
    const uint32_t laterPosition = call_game<uint32_t>(kSlotRelease, slot, bankBytes, laterBytesWord);
    if (!queue_until_accepted(0x0C02E868, kTransferCommand)) return kTimedOut;
    if (!word_becomes_nonzero(0x0C02E87E, kTransferAnswer)) return kTimedOut;
    if (laterPosition != 0) {
        const int32_t moved =
            call_game<int32_t>(kRangeCommand, laterPosition, laterPosition - bankBytes, load<uint32_t>(laterBytesWord));
        if (moved != 0) return moved;
        if (!driver_finishes_move(0x0C02E8AA)) return kTimedOut;
    }
    store<uint32_t>(kTransferRequest, 1);
    if (!word_becomes_zero(0x0C02E8C4, kTransferAnswer)) return kTimedOut;
    store<uint32_t>(kTransferRequest, 0);
    return kOk;
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C02E060, snd_aica_range_command, game::sound::aica_range_command)
VS2_GAME_FUNCTION(0x0C02E320, snd_driver_boot, game::sound::driver_boot)
VS2_GAME_FUNCTION(0x0C02E4B0, snd_slot_upload, game::sound::slot_upload)
VS2_GAME_FUNCTION(0x0C02E82C, snd_slot_unload, game::sound::slot_unload)
