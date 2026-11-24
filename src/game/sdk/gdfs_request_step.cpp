// The GD file system's request state machine: one step of the request at the head of the server's queue. The step
// asks the disc device (its method +16) for the state of the request in progress and acts on the answer code: it
// updates the request record, hands data over, finishes the request or reports an error to the callbacks.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kContextPointer = 0x0C18A4F8;       // word: the file system context
constexpr uint32_t kDecodeRecord = 0x0C02FEEC;         // engine_decode_record_with_header(context + 64, words out) -> 0 when decoded
constexpr uint32_t kDeviceStatusWord = 0x0C020DE4;     // gdfs_device_get_status_word()
constexpr uint32_t kNameBuffers[] = {0x0C1AA914, 0x0C1AA918, 0x0C1AA91C};   // arguments of the device's read call

// The file system context.
constexpr uint32_t kContextDevice = 12;                // the disc device object (a table of methods)
constexpr uint32_t kContextCurrent = 28;               // the request being served (0 when idle)
constexpr uint32_t kContextBusy = 32;                  // set while a step runs
constexpr uint32_t kContextCallback = 36, kContextCallbackArgument = 40;   // reports every finished request's error
constexpr uint32_t kContextFailed = 52;                // set when an error says the drive is gone
constexpr uint32_t kContextDecodeState = 64;

// A request record.
constexpr uint32_t kRequestOutput = 4, kRequestTable = 8, kRequestPosition = 20, kRequestResult = 24, kRequestStep = 28,
                   kRequestNextResult = 32, kRequestDone = 36, kRequestDoneArgument = 40, kRequestReport = 52,
                   kRequestReportArgument = 56, kRequestHandle = 60, kRequestDetail = 64, kRequestCode = 68,
                   kRequestKind = 72, kRequestPhase = 74, kRequestStatus = 80, kRequestError = 82;

// The device methods used here.
constexpr uint32_t kMethodPoll = 16, kMethodRead = 72, kMethodSize = 36;

// Request kinds (the s16 at +72) and the phase value stored at +74.
constexpr int16_t kKindData = 1, kKindDataStep = 3, kKindDataNext = 4, kKindRecord = 7, kKindNamed = 8;
constexpr int16_t kPhaseDone = 2;

// Device answer codes.
constexpr uint32_t kAnswerIdle = 0, kAnswerDone = 1, kAnswerDetail = 4, kAnswerFailed = 5, kAnswerFailedCommand = 64,
                   kAnswerSize = 65, kAnswerNone = 67;

constexpr int16_t kErrorDecode = -19, kErrorNamed = -28, kErrorMedium = -29, kErrorNoDisc = -23, kErrorStopped = -33,
                  kErrorOpen = -37;
constexpr uint32_t kCodeDiscOpen = 58, kCodeLidOpen = 260;
constexpr uint32_t kDeviceStatusNoDisc = 6;
constexpr uint32_t kRecordMask = 0x00FFFFFF;

}  // namespace

// gdfs_request_state_machine_step @0C020166: returns the device's answer code. While the step runs the context's
// busy word is 1. With no request in progress nothing else happens.
//   0, 1   the request finished: its kind (+72) is cleared, the status (+80) is the answer. For the answer 1 the
//          kind decides: 1 takes the polled value as the result and advances the position, 3 and 4 only mark the
//          phase done (4 first takes the next result and advances), 7 decodes a record into the request's table, and
//          8 starts a read through the device's method +72 (and keeps the request running).
//   4      the detail word (+64) comes from the answer; kind 1 also takes the first polled value as the result.
//   5, 64  the request failed: status, error (+82, the first polled word) and code (+68) are recorded; a medium
//          error (-29) becomes -23 when the device reports no disc, or -37 when the code is 260.
//   65     a size query through the device's method +36.
//   other  the status becomes the answer's low byte and the request is dropped.
// Errors -23 and -33 mark the context failed; the error is then reported to the context's callback and the
// request's own.
int32_t gdfs_request_state_machine_step() {
    constexpr uint32_t kAfterPoll = 0x0C02019C, kAfterRead = 0x0C0202A8, kAfterSize = 0x0C0202E4;
    constexpr uint32_t kAfterDone = 0x0C020220, kAfterContextReport = 0x0C0203B4, kAfterReport = 0x0C0203C4;
    GuestFrame frame(68);   // r9..r14, pr and 40 bytes of locals
    const auto context = [] { return load<uint32_t>(kContextPointer); };
    store<uint32_t>(context() + kContextBusy, 1);
    const uint32_t request = load<uint32_t>(context() + kContextCurrent);
    const LentRegister requestRegister(14, request);
    const uint32_t polled = frame[28];   // three words the poll fills in
    const uint32_t handle = request != 0 ? load<uint32_t>(request + kRequestHandle) : 0;
    const uint32_t pollMethod = load<uint32_t>(load<uint32_t>(context() + kContextDevice) + kMethodPoll);
    const uint32_t answer = call_game_returning_to<uint32_t>(kAfterPoll, pollMethod, handle, polled);
    const auto word = [&](uint32_t offset) { return load<uint32_t>(request + offset); };
    const auto setWord = [&](uint32_t offset, uint32_t value) { store<uint32_t>(request + offset, value); };
    const auto half = [&](uint32_t offset) { return load<int16_t>(request + offset); };
    const auto setHalf = [&](uint32_t offset, int32_t value) { store<uint16_t>(request + offset, static_cast<uint16_t>(value)); };

    // Reports the request's error: marks the context failed for the errors that say so and calls the context's
    // callback and the request's.
    const auto report_error = [&] {
        const int16_t error = half(kRequestError);
        if (error == kErrorNoDisc || error == kErrorStopped) store<uint32_t>(context() + kContextFailed, 1);
        if (load<uint32_t>(context() + kContextCallback) != 0) {
            const uint32_t current = context();
            call_game_returning_to(kAfterContextReport, load<uint32_t>(current + kContextCallback),
                                   load<uint32_t>(current + kContextCallbackArgument), static_cast<uint32_t>(half(kRequestError)),
                                   ContextPointer{request});
        }
        if (word(kRequestReport) != 0) {
            call_game_returning_to(kAfterReport, word(kRequestReport), word(kRequestReportArgument),
                                   static_cast<uint32_t>(half(kRequestError)), ContextPointer{request});
        }
    };

    if (request != 0) {
        switch (answer) {
            case kAnswerIdle:
            case kAnswerDone: {
                const int16_t kind = half(kRequestKind);
                store<uint32_t>(context() + kContextCurrent, 0);
                setHalf(kRequestStatus, static_cast<int32_t>(answer));
                setWord(kRequestHandle, 0);
                setHalf(kRequestKind, 0);
                if (answer != kAnswerDone) break;
                if (kind == kKindData) {
                    setWord(kRequestResult, load<uint32_t>(polled));
                    setWord(kRequestPosition, word(kRequestPosition) + word(kRequestStep));
                    setHalf(kRequestPhase, kPhaseDone);
                    if (word(kRequestDone) != 0) {
                        call_game_returning_to(kAfterDone, word(kRequestDone), word(kRequestDoneArgument), ContextPointer{request});
                    }
                } else if (kind == kKindDataStep) {
                    setHalf(kRequestPhase, kPhaseDone);
                } else if (kind == kKindDataNext) {
                    setWord(kRequestResult, word(kRequestNextResult));
                    setWord(kRequestPosition, word(kRequestPosition) + word(kRequestStep));
                    setHalf(kRequestPhase, kPhaseDone);
                } else if (kind == kKindRecord) {
                    if (call_game<uint32_t>(kDecodeRecord, context() + kContextDecodeState, frame[4]) != 0) {
                        setHalf(kRequestStatus, 5);
                        setHalf(kRequestError, kErrorDecode);
                        setWord(kRequestCode, 0);
                        report_error();
                    } else {
                        const uint32_t table = word(kRequestTable);
                        store<uint32_t>(table, load<uint32_t>(frame[4]));
                        store<uint32_t>(table + 4, load<uint32_t>(frame[8]));
                        store<uint32_t>(table + 8, load<uint32_t>(frame[12]));
                        store<uint32_t>(table + 12, load<uint32_t>(frame[16]));
                        store<uint32_t>(word(kRequestTable) + 16, load<uint32_t>(frame[20]) & kRecordMask);
                    }
                } else if (kind == kKindNamed) {
                    const uint32_t readMethod = load<uint32_t>(load<uint32_t>(context() + kContextDevice) + kMethodRead);
                    const uint32_t started = call_game_returning_to<uint32_t>(
                        kAfterRead, readMethod, kNameBuffers[0], kNameBuffers[1], word(kRequestOutput), kNameBuffers[2]);
                    if (started != 0) {
                        setWord(kRequestHandle, started);
                        setHalf(kRequestStatus, 4);
                        setHalf(kRequestKind, 6);
                        store<uint32_t>(context() + kContextCurrent, request);
                    } else {
                        setHalf(kRequestStatus, 5);
                        setHalf(kRequestError, kErrorNamed);
                        setWord(kRequestCode, 0);
                        store<uint32_t>(word(kRequestOutput), 0);
                        report_error();
                    }
                }
                break;
            }
            case kAnswerDetail:
                setWord(kRequestDetail, load<uint32_t>(polled + 8));
                if (half(kRequestKind) == kKindData) setWord(kRequestResult, load<uint32_t>(polled));
                break;
            case kAnswerFailed:
            case kAnswerFailedCommand:
                setHalf(kRequestStatus, static_cast<int32_t>(answer));
                setHalf(kRequestError, static_cast<int32_t>(load<uint32_t>(polled)));
                setWord(kRequestCode, load<uint32_t>(polled + 4));
                setWord(kRequestHandle, 0);
                store<uint32_t>(context() + kContextCurrent, 0);
                if (half(kRequestError) == kErrorMedium) {
                    if (word(kRequestCode) == kCodeDiscOpen) {
                        const uint32_t status = call_game<uint32_t>(kDeviceStatusWord);
                        if (status == kDeviceStatusNoDisc || status == 0) setHalf(kRequestError, kErrorNoDisc);
                    } else if (word(kRequestCode) == kCodeLidOpen) {
                        setHalf(kRequestError, kErrorOpen);
                    }
                }
                report_error();
                break;
            case kAnswerSize: {
                const uint32_t sizeMethod = load<uint32_t>(load<uint32_t>(context() + kContextDevice) + kMethodSize);
                const uint32_t size = call_game_returning_to<uint32_t>(kAfterSize, sizeMethod, word(kRequestHandle), frame[0]);
                if (size == 0) {
                    setHalf(kRequestPhase, static_cast<int32_t>(load<int32_t>(frame[0]) > 0 ? 0 : kPhaseDone));
                    setWord(kRequestResult, word(kRequestNextResult));
                } else if (size == 1) {
                    setWord(kRequestResult, load<uint32_t>(frame[0]));
                }
                break;
            }
            case kAnswerNone:
                break;
            default:
                setHalf(kRequestStatus, static_cast<int32_t>(answer & 0xFF));
                setWord(kRequestHandle, 0);
                store<uint32_t>(context() + kContextCurrent, 0);
                break;
        }
    }
    store<uint32_t>(context() + kContextBusy, 0);
    return static_cast<int32_t>(answer);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C020166, gdfs_request_state_machine_step, game::sdk::gdfs_request_state_machine_step)
