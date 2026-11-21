// Making a sound bank resident on the sound driver.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {

// sound_bank_request @0C124964: `bank` indexes the bank-descriptor word table (+0x0C3624E4 holds its address; the
// highest valid index is the word at kBankLimit). The descriptor is
//  * negative: not a bank, nothing happens;
//  * at least 0x70000000: a ready-made driver command, sent through sound_command with a zero argument;
//  * otherwise a bank request, honoured only when all of kRequestMask's bits are set. The bank is skipped when its
//    entry in the loaded-bank table (0x0C3624EC) already equals the current load generation (0x0C36241C). Otherwise the
//    descriptor is queued to the driver, the queue result is logged, a non-zero result is a fatal error (code 149) and
//    the loaded-bank entry is brought up to date.
void sound_bank_request(uint32_t bank) {
    constexpr uint32_t kBankLimit = 0x0C3624F0;
    constexpr uint32_t kDescriptorTablePointer = 0x0C3624E4;
    constexpr uint32_t kLoadedTablePointer = 0x0C3624EC;
    constexpr uint32_t kLoadGeneration = 0x0C36241C;
    constexpr uint32_t kRequestCounter = 0x0C1AA880;
    constexpr int32_t kCommandBase = 0x70000000;
    constexpr uint32_t kRequestMask = 168;
    constexpr uint32_t kQueueCommand = 0x0C02EC34;     // snd_queue_command(descriptor): 0 on success
    constexpr uint32_t kLogCommand = 0x0C1241AC;       // snd_log_command(bank, queue result)
    constexpr uint32_t kSoundCommand = 0x0C124A2C;     // sound_command(command, argument)
    constexpr uint32_t kFatalError = 0x0C10D9EC;       // fatal_error(address, code)
    constexpr uint32_t kLogReturnAddress = 0x0C1249DE; // the address the logging call returns to, passed as "where"
    constexpr uint32_t kQueueFailureCode = 149;
    constexpr uint32_t kFrameBytes = 16;               // three saved registers and the return address

    const int32_t signed_bank = static_cast<int32_t>(bank);
    if (signed_bank < 0) return;
    if (signed_bank > load<int32_t>(kBankLimit)) return;
    const uint32_t offset = bank << 2;
    const uint32_t descriptor_address = load<uint32_t>(kDescriptorTablePointer) + offset;
    const uint32_t descriptor = load<uint32_t>(descriptor_address);
    if (static_cast<int32_t>(descriptor) < 0) return;

    if (static_cast<int32_t>(descriptor) >= kCommandBase) {
        tail_call_game<void>(kSoundCommand, descriptor, 0u);
        return;
    }
    if ((descriptor & kRequestMask) != kRequestMask) return;
    if (load<uint32_t>(load<uint32_t>(kLoadedTablePointer) + offset) == load<uint32_t>(kLoadGeneration)) return;

    uint32_t queue_result;
    {
        GuestFrame frame(kFrameBytes);
        store<uint32_t>(kRequestCounter, load<uint32_t>(kRequestCounter) + 1);
        queue_result = call_game<uint32_t>(kQueueCommand, load<uint32_t>(descriptor_address));
        call_game<void>(kLogCommand, bank, queue_result);
    }
    if (queue_result != 0) {
        tail_call_game<void>(kFatalError, kLogReturnAddress, kQueueFailureCode);
        return;
    }
    store<uint32_t>(load<uint32_t>(kLoadedTablePointer) + offset, load<uint32_t>(kLoadGeneration));
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C124964, sound_bank_request, game::sound::sound_bank_request)
