// The per-port memory-card workers behind the drive operations (save/drive_retry.cpp): reading the card's media
// information into the drive header, and reading or writing a file's blocks in the access phases the card asks for.
//
// Each worker talks to the card through the Maple layer: it sends a request, then yields to the other tasks
// (task_yield_thunk) until the answer for that request has arrived, and checks after every step that the card is
// still there. Maple answer codes: 7 acknowledge, 8 data, 251 file error, 252 "send again".
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotUnits = 0x0C12A8D0;        // word per drive slot: the Maple unit it talks to
constexpr uint32_t kWriteHook = 0x0C18AB50;        // word: optional hook giving a write's final answer (0: none)

// Called functions.
constexpr uint32_t kTaskYield = 0x0C03F322;        // task_yield_thunk(): sleep one frame
constexpr uint32_t kPortCanStart = 0x0C03F278;     // io_port_can_start(slot) -> nonzero when a request may start
constexpr uint32_t kGetAnswer = 0x0C0310EE;        // maple_get_port_entry(unit) -> the unit's latest answer entry
constexpr uint32_t kGetDeviceRecord = 0x0C031102;  // maple_touch_request_entry(unit) -> the unit's device record
constexpr uint32_t kCheckDevice = 0x0C0313D4;      // maple_device_entry_check_thunk(unit)
constexpr uint32_t kRequestMediaInfo = 0x0C03121A; // (unit, function, partition) -> request id, < 0 when not sent
constexpr uint32_t kAnswerArrived = 0x0C03111E;    // (unit, request id) -> nonzero once its answer is in
constexpr uint32_t kCardRemoved = 0x0C0313CE;      // (unit) -> nonzero when the unit's device went away
constexpr uint32_t kReadDeviceInfo =
    0x0C031454;   // pad_read_port_info_five_fields(fields, device record) -> < 0 on failure
constexpr uint32_t kRequestBlockRead = 0x0C031260; // (unit, function, partition, phase; block) -> request id
constexpr uint32_t kRequestBlockWrite = 0x0C03128C;  // (unit, function, partition, phase; block, data, words)
constexpr uint32_t kRequestWriteStatus = 0x0C0312C0; // (unit, function, partition, phase; block) -> request id
constexpr uint32_t kCopyWords = 0x0C052618;        // util_copy_words_aligned(destination, source, bytes)

constexpr uint32_t kStorageFunction = 2;           // the Maple function code of a memory card
constexpr uint32_t kPartition = 0;

// The unit's device record and answer entries.
constexpr uint32_t kDevicePresent = 0;             // byte (of the answer entry): nonzero while a device is there
constexpr uint32_t kDeviceFlags = 0;               // word of the device record
constexpr uint32_t kDeviceReady = 2;               // its "storage function ready" bit
constexpr uint32_t kAnswerCode = 4;                // byte: Maple answer code
constexpr uint32_t kAnswerFrame = 8;               // word: the answer's frame
constexpr uint32_t kAnswerWord = 12;               // word: the write status the answer carries
constexpr uint32_t kMediaInfoPayload = 8;          // media info: offset of the fields in the frame
constexpr uint32_t kBlockPayload = 12;             // block read: offset of the block data in the frame
constexpr uint32_t kAcknowledge = 7, kData = 8, kFileError = 251, kSendAgain = 252;

// Drive header fields filled from the media information.
constexpr uint32_t kHeaderVolumeIcon = 36;         // the info's bytes +14 and +15
constexpr uint32_t kHeaderInfoByte15 = 40;
constexpr uint32_t kHeaderWord44 = 44;             // always 511
constexpr uint32_t kHeaderWord56 = 56;             // always 128 (leading_limit in DriveHeader)
constexpr uint32_t kHeaderReadPhases = 60;         // read accesses per block (device info halfword +6)
constexpr uint32_t kHeaderWritePhases = 64;        // write accesses per block (device info halfword +4)
constexpr uint32_t kHeaderReadPhaseBytes = 68;     // 512 / the read accesses: bytes per read phase
constexpr uint32_t kHeaderWritePhaseBytes = 72;    // 512 / the write accesses: bytes per write phase
constexpr uint32_t kWord44Value = 511, kWord56Value = 128;

// Halfwords of the media information (read through the mode block's handler) and the header word each goes to;
// the bytes +14/+15 are taken directly.
struct InfoField {
    uint32_t info, header;
};
constexpr InfoField kInfoHalfwords[] = {
    {0, 0},   {2, 4},   {4, 8},   {6, 12},  // highest block, partition, system area, allocation table
    {8, 16},  {10, 20}, {12, 24},           // table blocks, directory, directory blocks
    {16, 28}, {18, 32}, {20, 52},          // save area, save blocks, and the word after them
};

constexpr int32_t kOk = 0;
constexpr int32_t kErrorRemoved = -208;
constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorWriteFailed = -192;
constexpr int32_t kErrorFailed = -65536;

constexpr uint32_t kMediaInfoFrameBytes = 48;      // r8..r14, the return address and 16 bytes of locals
constexpr uint32_t kReadFrameBytes = 44;           // r8..r14, the return address and three locals
constexpr uint32_t kWriteFrameBytes = 64;          // r8..r14, the return address and eight locals

void yield() { call_game(kTaskYield); }

bool card_removed(uint32_t unit) { return call_game<uint32_t>(kCardRemoved, unit) != 0; }

void await_answer(uint32_t loopHead, uint32_t unit, int32_t request) {
    while (call_game<uint32_t>(kAnswerArrived, unit, request) == 0) {
        yield();
        loop_back_edge(loopHead);
    }
}

uint32_t slot_unit(uint32_t slot) { return load<uint32_t>(kSlotUnits + 4 * slot); }

// A 16-bit field of a Maple frame, read through the mode block's handler (which knows the frame's byte order).
uint32_t read_frame_halfword(uint32_t frame, uint32_t offset) {
    const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kReadHandlerOffset);
    return call_game<uint32_t>(handler, frame, offset) & 0xFFFF;
}

}  // namespace

// Reads the media information of the card in drive slot `slot` into the drive header `header`: block layout, then
// the device's access counts per block and the bytes per access phase they give. Returns 0, -208 when the card
// went away, or -255 when no ready card answers.
int32_t read_media_info(uint32_t slot, uint32_t header) {
    GuestFrame frame(kMediaInfoFrameBytes);
    const uint32_t deviceInfo = frame[4];   // filled by pad_read_port_info_five_fields
    const uint32_t unit = slot_unit(slot);
    store<uint32_t>(frame[0], call_game<uint32_t>(kGetAnswer, unit));
    const uint32_t device = call_game<uint32_t>(kGetDeviceRecord, unit);
    if (load<int8_t>(load<uint32_t>(frame[0]) + kDevicePresent) == 0 ||
        (load<uint32_t>(device + kDeviceFlags) & kDeviceReady) == 0) {
        yield();
        return kErrorNoDrive;
    }

    call_game(kCheckDevice, unit);
    uint32_t info = 0;
    for (;;) {
        int32_t request;
        for (;;) {
            call_game(kGetAnswer, unit);
            request = call_game<int32_t>(kRequestMediaInfo, unit, kStorageFunction, kPartition);
            if (request >= 0) break;
            yield();
            loop_back_edge(0x0C03ED78);
        }
        await_answer(0x0C03ED94, unit, request);
        const uint32_t answer = call_game<uint32_t>(kGetAnswer, unit);
        if (card_removed(unit)) {
            yield();
            return kErrorRemoved;
        }
        const uint32_t code = load<uint8_t>(answer + kAnswerCode);
        info = load<uint32_t>(answer + kAnswerFrame) + kMediaInfoPayload;
        if (code == kData) break;
        if (code != kSendAgain) return kErrorNoDrive;
        loop_back_edge(0x0C03ED76);
    }

    for (const InfoField& field : kInfoHalfwords) {
        store<uint32_t>(header + field.header, read_frame_halfword(info, field.info));
    }
    store<uint32_t>(header + kHeaderWord56, kWord56Value);
    store<uint32_t>(header + kHeaderVolumeIcon, load<uint8_t>(info + 14));
    store<uint32_t>(header + kHeaderInfoByte15, load<uint8_t>(info + 15));
    store<uint32_t>(header + kHeaderWord44, kWord44Value);

    const uint32_t deviceAgain = call_game<uint32_t>(kGetDeviceRecord, unit);
    if (call_game<int32_t>(kReadDeviceInfo, deviceInfo, deviceAgain) < 0) {
        yield();
        return kErrorNoDrive;
    }
    store<uint32_t>(header + kHeaderReadPhases, load<uint16_t>(deviceInfo + 6));
    store<uint32_t>(header + kHeaderWritePhases, load<uint16_t>(deviceInfo + 4));
    store<uint32_t>(header + kHeaderReadPhaseBytes, game_div(kBlockBytes, load<uint16_t>(deviceInfo + 6)));
    store<uint32_t>(header + kHeaderWritePhaseBytes, game_div(kBlockBytes, load<uint16_t>(deviceInfo + 4)));
    return kOk;
}

// Reads block `firstBlock` of the card in drive slot `slot` into `buffer`, one access phase at a time (the drive
// header's phase count, so many bytes each). A phase the card asks to send again is requested again. Returns 0,
// -208 when the card went away, -65536 on a file error or -255 when the card cannot be used.
int32_t read_blocks(uint32_t slot, uint32_t firstBlock, uint32_t buffer) {
    GuestFrame frame(kReadFrameBytes);
    const uint32_t blockWord = frame[8], phasesDoneWord = frame[0], answerWord = frame[4];
    store<uint32_t>(blockWord, firstBlock);
    store<uint32_t>(phasesDoneWord, buffer);
    const DriveRecord drive(kDriveRecords + multiply_32(slot, kDriveRecordBytes));
    if (call_game<uint32_t>(kPortCanStart, slot) == 0) {
        yield();
        return kErrorNoDrive;
    }
    const uint32_t unit = slot_unit(slot);
    call_game(kGetAnswer, unit);
    uint32_t destination = load<uint32_t>(phasesDoneWord);
    store<uint32_t>(phasesDoneWord, 0);   // the buffer word now counts the phases read
    uint32_t phase = 0;

    for (;;) {
        const int32_t phases = load<int32_t>(drive.header() + kHeaderReadPhases);
        if (load<int32_t>(phasesDoneWord) >= phases) return kOk;
        loop_back_edge(0x0C03EFA0);
        uint32_t data = 0;
        for (;;) {
            loop_back_edge(0x0C03EF7C);
            if (card_removed(unit)) return kErrorRemoved;
            int32_t request;
            {
                PushedWords block{load<uint32_t>(blockWord)};
                request = call_game<int32_t>(kRequestBlockRead, unit, kStorageFunction, kPartition, phase);
            }
            if (request < 0) {
                yield();
                continue;
            }
            await_answer(0x0C03EFA6, unit, request);
            store<uint32_t>(answerWord, call_game<uint32_t>(kGetAnswer, unit));
            if (card_removed(unit)) return kErrorRemoved;
            const uint32_t code = load<uint8_t>(load<uint32_t>(answerWord) + kAnswerCode);
            data = load<uint32_t>(load<uint32_t>(answerWord) + kAnswerFrame);
            if (code == kData) break;
            if (code == kFileError) return kErrorFailed;
            if (code != kSendAgain) return kErrorNoDrive;
            loop_back_edge(0x0C03EFA0);
        }
        call_game(kCopyWords, destination, data + kBlockPayload,
                  load<uint32_t>(drive.header() + kHeaderReadPhaseBytes));
        ++phase;
        destination += load<uint32_t>(drive.header() + kHeaderReadPhaseBytes);
        store<uint32_t>(phasesDoneWord, load<uint32_t>(phasesDoneWord) + 1);
    }
}

// Writes `buffer` to block `firstBlock` of the card in drive slot `slot`, one access phase at a time, then asks for
// the write's final status (from the write hook when one is installed and answers, else from the card's answer).
// A step the card asks to send again is repeated. Returns 0, -208 when the card went away, -192 on a file error or
// -255 when the card cannot be used.
int32_t write_blocks(uint32_t slot, uint32_t firstBlock, uint32_t buffer) {
    GuestFrame frame(kWriteFrameBytes);
    const uint32_t phaseBytesWord = frame[0], cursorWord = frame[4], slotWord = frame[8];
    const uint32_t statusCode = frame[12], statusWord = frame[16], driveWord = frame[20];
    const uint32_t answerWord = frame[24], phasesDoneWord = frame[28];
    store<uint32_t>(slotWord, slot);
    store<uint32_t>(phaseBytesWord, buffer);
    store<uint32_t>(driveWord, kDriveRecords + multiply_32(load<uint32_t>(slotWord), kDriveRecordBytes));
    if (call_game<uint32_t>(kPortCanStart, load<uint32_t>(slotWord)) == 0) {
        yield();
        return kErrorNoDrive;
    }
    const uint32_t unit = slot_unit(load<uint32_t>(slotWord));
    call_game(kGetAnswer, unit);
    store<uint32_t>(cursorWord, load<uint32_t>(phaseBytesWord));
    store<uint32_t>(phaseBytesWord,
                    load<uint32_t>(DriveRecord(load<uint32_t>(driveWord)).header() + kHeaderWritePhaseBytes));
    store<uint32_t>(phasesDoneWord, 0);
    uint32_t phase = 0;

    for (;;) {
        const uint32_t header = DriveRecord(load<uint32_t>(driveWord)).header();
        if (load<int32_t>(phasesDoneWord) >= load<int32_t>(header + kHeaderWritePhases)) break;
        for (;;) {
            loop_back_edge(0x0C03F0C4);
            if (card_removed(unit)) return kErrorRemoved;
            const int32_t words = game_div(load<int32_t>(phaseBytesWord), 4);
            int32_t request;
            {
                PushedWords arguments{static_cast<uint32_t>(words), load<uint32_t>(cursorWord), firstBlock};
                request = call_game<int32_t>(kRequestBlockWrite, unit, kStorageFunction, kPartition, phase);
            }
            if (request < 0) {
                yield();
                continue;
            }
            await_answer(0x0C03F0FA, unit, request);
            store<uint32_t>(answerWord, call_game<uint32_t>(kGetAnswer, unit));
            if (card_removed(unit)) return kErrorRemoved;
            const uint32_t code = load<uint8_t>(load<uint32_t>(answerWord) + kAnswerCode);
            if (code == kAcknowledge) break;
            if (code != kSendAgain) return kErrorNoDrive;
        }
        ++phase;
        store<uint32_t>(cursorWord, load<uint32_t>(cursorWord) + load<uint32_t>(phaseBytesWord));
        store<uint32_t>(phasesDoneWord, load<uint32_t>(phasesDoneWord) + 1);
    }

    for (;;) {
        if (card_removed(unit)) return kErrorRemoved;
        int32_t request;
        {
            PushedWords block{firstBlock};
            request = call_game<int32_t>(kRequestWriteStatus, unit, kStorageFunction, kPartition, phase);
        }
        if (request < 0) {
            yield();
            loop_back_edge(0x0C03F14E);
            continue;
        }
        await_answer(0x0C03F174, unit, request);
        store<uint32_t>(cursorWord, call_game<uint32_t>(kGetAnswer, unit));
        if (card_removed(unit)) return kErrorRemoved;
        store<uint32_t>(phaseBytesWord, load<uint32_t>(kWriteHook));
        // The hook (slot, block, &code, &word) fills the status itself when it returns nonzero.
        const bool hookAnswered = load<uint32_t>(phaseBytesWord) != 0 &&
                                  call_game<uint32_t>(load<uint32_t>(phaseBytesWord), load<uint32_t>(slotWord),
                                                      firstBlock, statusCode, statusWord) != 0;
        if (!hookAnswered) {
            store<uint8_t>(statusCode, load<uint8_t>(load<uint32_t>(cursorWord) + kAnswerCode));
            store<uint32_t>(statusWord, load<uint32_t>(load<uint32_t>(cursorWord) + kAnswerWord));
        }
        const uint32_t code = load<uint8_t>(statusCode);
        if (code == kAcknowledge) return kOk;
        if (code == kFileError) return kErrorWriteFailed;
        if (code != kSendAgain) return kErrorNoDrive;
        loop_back_edge(0x0C03F14E);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C03ED2C, io_port_read_media_info, game::save::read_media_info)
VS2_GAME_FUNCTION(0x0C03EF06, io_port_read_blocks, game::save::read_blocks)
VS2_GAME_FUNCTION(0x0C03F03A, io_port_write_blocks, game::save::write_blocks)
