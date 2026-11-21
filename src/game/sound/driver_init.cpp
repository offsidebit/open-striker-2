// Start-up of the sound system: the voice table, the driver image and the first voice commands.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

constexpr uint32_t kParameterA = 0x0C3624E4;       // words set from the arguments
constexpr uint32_t kParameterB = 0x0C3624EC;
constexpr uint32_t kParameterC = 0x0C3624F0;
constexpr uint32_t kCounter = 0x0C3624E8;          // cleared
constexpr uint32_t kVoiceTable = 0x0C362420;       // 12 voice records of 16 bytes
constexpr uint32_t kVoiceTableBytes = 192;
constexpr uint32_t kVoiceRecordBytes = 16;
constexpr uint32_t kVoiceClearOffset = 4;          // bytes 4..10 of a record are cleared
constexpr uint32_t kVoiceClearBytes = 7;
constexpr uint32_t kDriverAssetHandle = 0x0C362544;

constexpr uint32_t kResolveAsset = 0x0C122F5C;     // (id) -> asset entry
constexpr uint32_t kLoadAsset = 0x0C122F6C;        // (argument, entry) -> 0 on success
constexpr uint32_t kBootDriver = 0x0C02E320;       // (image, flag) -> 0 on success
constexpr uint32_t kVoiceCommand = 0x0C02E956;     // (voice, command, parameter)
constexpr uint32_t kFatalError = 0x0C10D9EC;       // (return address, code)

constexpr uint32_t kDriverAssetId = 0x001D0000;
constexpr int32_t kFreeVoice = -1;
constexpr uint32_t kLoadFailedCode = 144;
constexpr uint32_t kBootFailedCode = 145;
// Return addresses the original passes to the fatal-error report (the instruction after the failing call).
constexpr uint32_t kAfterLoadAsset = 0x0C12432A;
constexpr uint32_t kAfterBootDriver = 0x0C12433E;
constexpr uint32_t kFirstCommand = 0x000100A0;
constexpr uint32_t kSecondCommand = 0x000800A0;

}  // namespace

// Records the three parameters, frees every voice record, loads the driver asset (`load_argument`) and boots
// the driver, then sends the two start-up voice commands (the second as a tail call). Failure of the load or
// the boot ends in the fatal-error report with code 144 or 145.
uint32_t sound_system_init(uint32_t parameter_c, uint32_t parameter_a, uint32_t parameter_b, uint32_t load_argument) {
    uint32_t failed_code = 0;
    uint32_t failed_address = 0;
    {
        GuestFrame frame(16);  // saved register, return address and two locals
        store<uint32_t>(frame[4], load_argument);
        store<uint32_t>(kParameterA, parameter_a);
        store<uint32_t>(kParameterB, parameter_b);
        store<uint32_t>(kParameterC, parameter_c);
        store<uint32_t>(kCounter, 0);
        store<uint32_t>(frame[0], kVoiceTable);
        for (uint32_t record = kVoiceTable; record < kVoiceTable + kVoiceTableBytes; record += kVoiceRecordBytes) {
            store<int32_t>(record, kFreeVoice);
            for (uint32_t i = 0; i < kVoiceClearBytes; ++i) store<uint8_t>(record + kVoiceClearOffset + i, 0);
        }
        const uint32_t entry = call_game<uint32_t>(kResolveAsset, kDriverAssetId);
        store<uint32_t>(kDriverAssetHandle, entry);
        if (call_game<uint32_t>(kLoadAsset, load_argument, entry) != 0) {
            failed_code = kLoadFailedCode;
            failed_address = kAfterLoadAsset;
        } else if (call_game<uint32_t>(kBootDriver, load<uint32_t>(kDriverAssetHandle), 0u) != 0) {
            failed_code = kBootFailedCode;
            failed_address = kAfterBootDriver;
        } else {
            call_game<uint32_t>(kVoiceCommand, 0u, kFirstCommand, 0u);
        }
    }
    if (failed_code != 0) return tail_call_game<uint32_t>(kFatalError, failed_address, failed_code);
    return tail_call_game<uint32_t>(kVoiceCommand, 0u, kSecondCommand, 0u);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C1242D8, sound_system_init, game::sound::sound_system_init)
