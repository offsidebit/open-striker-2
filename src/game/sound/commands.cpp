// Sound commands: sound-effect shortcuts, the global/voice command encoders
// and the frame-countdown cues built on them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

constexpr uint32_t kQueueCommand = 0x0C02EC34;       // snd_queue_command(word)
constexpr uint32_t kGlobalCommand = 0x0C02EB68;      // snd_global_command(channel, code, value)
constexpr uint32_t kBankRequest = 0x0C124964;        // sound_bank_request(bank)
constexpr uint32_t kSoundCommand = 0x0C124A2C;       // sound_command(0x7000xxxx, argument)
constexpr uint32_t kPlaySeA = 0x0C11603E;
constexpr uint32_t kPlaySeB = 0x0C116052;

constexpr uint32_t kSeArgumentA = 0x0C2DB4E2;        // byte: argument of effect A
constexpr uint32_t kSeArgumentB = 0x0C2DB4E3;        // byte: argument of effect B
constexpr uint32_t kCommandSeA = 0x70000002;
constexpr uint32_t kCommandSeB = 0x70000003;
constexpr uint32_t kCommandReset = 0x70000000;
constexpr uint32_t kCommandCue8 = 0x70000008;
constexpr uint32_t kCommandCue7 = 0x70000007;
constexpr uint32_t kCommandCue12 = 0x7000000C;

constexpr uint32_t kCueCountdown = 0x0C362298;       // word: frames left before a cue fires
constexpr uint32_t kCueSwitchFrame = 36;
constexpr uint32_t kCueBankSwitch = 103;
constexpr uint32_t kCueBankEnd = 102;

constexpr uint32_t kDelayCounter = 0x0C2E20A4;       // halfword: frames until the delayed effect
constexpr uint32_t kDelayedEffectIndex = 0x0C2E20A0; // word: index into kDelayedEffectTable
constexpr uint32_t kDelayedEffectTable = 0x0C134568; // words: bank argument of the delayed effects

constexpr uint32_t kObjectUpdate = 0x0C0ED614;       // takes a pointer to a small record as its fifth argument
constexpr uint32_t kObjectByteOffset = 199;

constexpr int32_t kBadCommand = -2;

// Command words of the driver: bits 24-27 channel (voice commands), the
// low 16 bits the code, bits 16 and up the value.
constexpr uint32_t kChannelMask = 15;
constexpr int kVoiceChannelLimit = 12;
constexpr uint32_t kCodeHighByte = 0xFF00;
constexpr uint32_t kValueMask7 = 127;

uint32_t sign_extended_byte(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
}

}  // namespace

// Requests the bank, then sends command 0x70000002 with the stored byte
// (sign-extended, as the original loads it).
uint32_t play_effect_a(uint32_t bank) {
    {
        GuestFrame frame(4);  // pr
        call_game<void>(kBankRequest, bank);
    }
    return tail_call_game<uint32_t>(kSoundCommand, kCommandSeA, sign_extended_byte(kSeArgumentA));
}

// Requests the bank, then sends command 0x70000003 with the stored byte.
uint32_t play_effect_b(uint32_t bank) {
    {
        GuestFrame frame(4);  // pr
        call_game<void>(kBankRequest, bank);
    }
    return tail_call_game<uint32_t>(kSoundCommand, kCommandSeB, sign_extended_byte(kSeArgumentB));
}

// Counts the cue timer down one frame: at frame 36 plays effect B with
// bank 103, when it runs out plays it with bank 102.
void voice_cue_tick() {
    if (load<uint32_t>(kCueCountdown) == 0) return;
    const uint32_t remaining = load<uint32_t>(kCueCountdown) - 1;
    store<uint32_t>(kCueCountdown, remaining);
    if (remaining == kCueSwitchFrame) {
        play_effect_b(kCueBankSwitch);
        return;
    }
    if (load<uint32_t>(kCueCountdown) == 0) play_effect_b(kCueBankEnd);
}

// Clears the cue timer, resets global command 0x10A4 and sends command 0x70000000.
uint32_t cue_reset_main() {
    store<uint32_t>(kCueCountdown, 0);
    {
        GuestFrame frame(4);  // pr
        call_game<uint32_t>(kGlobalCommand, 0u, 4260u, 0u);
    }
    return tail_call_game<uint32_t>(kSoundCommand, kCommandReset, 0u);
}

// Same with command 0x70000007.
uint32_t cue_reset_7() {
    store<uint32_t>(kCueCountdown, 0);
    {
        GuestFrame frame(4);  // pr
        call_game<uint32_t>(kGlobalCommand, 0u, 4260u, 0u);
    }
    return tail_call_game<uint32_t>(kSoundCommand, kCommandCue7, 0u);
}

// Clears the cue timer and sends command 0x7000000C with `argument`.
uint32_t cue_command_12(uint32_t argument) {
    store<uint32_t>(kCueCountdown, 0);
    return tail_call_game<uint32_t>(kSoundCommand, kCommandCue12, argument);
}

// Clears the cue timer and sends command 0x70000008.
uint32_t cue_command_8() {
    store<uint32_t>(kCueCountdown, 0);
    return tail_call_game<uint32_t>(kSoundCommand, kCommandCue8, 0u);
}

// Calls the sound object update 0x0C0ED614 with a small local record
// (byte 0 = 0, byte 4 = the object's byte at +199); the callee may change
// the local's second byte, which is written back to the object. Returns the
// callee's result.
uint32_t object_update(uint32_t object, uint32_t second) {
    GuestFrame frame(16);  // saved r13 and pr, and 8 bytes of locals
    const uint32_t local = frame[0];
    store<uint8_t>(local + 4, load<uint8_t>(object + kObjectByteOffset));
    store<uint8_t>(local, 0);
    const PushedWords pushed{local};  // fifth argument, on the stack: the address of the locals
    const uint32_t result = call_game<uint32_t>(kObjectUpdate, object, second, load<uint32_t>(object), 0u);
    store<uint8_t>(object + kObjectByteOffset, load<uint8_t>(local + 4));
    return result;
}

// Counts the delayed-effect timer down; when it reaches zero plays effect A
// with the bank argument selected by the effect index.
void delayed_effect_tick() {
    if (load<uint16_t>(kDelayCounter) == 0) return;
    store<uint16_t>(kDelayCounter, static_cast<uint16_t>(load<int16_t>(kDelayCounter) - 1));
    if (load<int16_t>(kDelayCounter) != 0) return;
    const uint32_t index = load<uint32_t>(kDelayedEffectIndex);
    play_effect_a(load<uint32_t>(kDelayedEffectTable + 4 * index));
}

// Encodes a global command word and queues it. Three codes are known:
// 0xA4 (two words are queued when the first is accepted), 0x10A4 and 0x20A4;
// anything else returns -2.
int global_command(uint32_t channel, uint32_t code, uint32_t value) {
    uint32_t word = ((channel & kChannelMask) << 8) + code;
    switch (code) {
        case 0xA4: {
            const uint32_t first = ((0x7F00 & value) << 8) + 0x70A4;
            uint32_t result;
            {
                GuestFrame frame(12);  // saved r13, r14 and pr
                result = call_game<uint32_t>(kQueueCommand, first);
            }
            if (result != 0) return static_cast<int>(result);
            word = ((kValueMask7 & value) << 16) + 0xA4;
            break;
        }
        case 0x10A4:
            word += (value & kChannelMask) << 16;
            break;
        case 0x20A4:
            word += ((value + 64) & kValueMask7) << 16;
            break;
        default:
            return kBadCommand;
    }
    return static_cast<int>(call_game<uint32_t>(kQueueCommand, word));
}

// Encodes a channel command word (channel in bits 8-11, code in the low bits) and queues it; -2 for an
// unknown code. 0xA5 first queues a word carrying bits 8-14 of the value and gives up if that fails; the
// others add a value field in bits 16 and up (masked to 7 or 4 bits, or offset by 64 first).
int channel_command(uint32_t channel, uint32_t code, uint32_t value) {
    constexpr uint32_t kSavedBytes = 16;  // three registers and the return address
    const uint32_t channelBits = (channel & kChannelMask) << 8;
    const uint32_t value7 = (value & kValueMask7) << 16;
    uint32_t word = channelBits + code;
    switch (code) {
        case 0xA5: {
            int result;
            {
                GuestFrame frame(kSavedBytes);
                result = call_game<int>(kQueueCommand, ((0x7F00 & value) << 8) + channelBits + 0x70A5);
            }
            if (result != 0) return result;
            word = channelBits + value7 + 0xA5;
            break;
        }
        case 0xA6:
            word += value7 + ((value & 0x80) << 5);  // bit 7 of the value also goes to bit 12
            break;
        case 0x10A5:
            word += value7;
            break;
        case 0xA7:
        case 0x10A7:
        case 0x20A5:
        case 0x30A5:
        case 0x40A5:
            word += ((value + 64) & kValueMask7) << 16;
            break;
        case 0x50A5:
            word += (value & kChannelMask) << 16;
            break;
        default:
            return kBadCommand;
    }
    return static_cast<int>(call_game<uint32_t>(kQueueCommand, word));
}

// Encodes a per-voice command word (voice 0-11) and queues it; -2 for a bad
// voice or code. Codes with no value byte (high byte zero) and a few others
// are queued as they are; the rest carry a masked value in bits 16 and up.
int voice_command(uint32_t voice, uint32_t code, uint32_t value) {
    const uint32_t voice_index = voice & 0xFFFF;
    if (static_cast<int32_t>(voice_index) >= kVoiceChannelLimit) return kBadCommand;
    uint32_t word = (((voice_index & kChannelMask) << 16) << 8) + code;
    if ((code & kCodeHighByte) != 0) {
        uint32_t masked;
        switch (code) {
            case 672:
            case 928:
                return static_cast<int>(call_game<uint32_t>(kQueueCommand, word));
            case 416:
            case 1184:
            case 2464:
            case 2720:
            case 4256:
                masked = value & kValueMask7;
                break;
            case 1440:
            case 1696:
            case 1952:
            case 4512:
                masked = (value + 64) & kValueMask7;
                break;
            case 7072:
                masked = value & kChannelMask;
                break;
            case 10400:
            case 10656:
            case 12448:
                masked = (value - 1) & kChannelMask;
                break;
            default:
                return kBadCommand;
        }
        word += masked << 16;
    }
    return static_cast<int>(call_game<uint32_t>(kQueueCommand, word));
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C11603E, snd_play_se_a, game::sound::play_effect_a)
VS2_GAME_FUNCTION(0x0C116052, snd_play_se_b, game::sound::play_effect_b)
VS2_GAME_FUNCTION(0x0C115F24, voice_cue_tick, game::sound::voice_cue_tick)
VS2_GAME_FUNCTION(0x0C115F9A, snd_cmd_reset_main, game::sound::cue_reset_main)
VS2_GAME_FUNCTION(0x0C115F6A, snd_cue_reset_7, game::sound::cue_reset_7)
VS2_GAME_FUNCTION(0x0C115F88, snd_cue_cmd_12, game::sound::cue_command_12)
VS2_GAME_FUNCTION(0x0C115F4A, snd_cue_cmd_8, game::sound::cue_command_8)
VS2_GAME_FUNCTION(0x0C094EE2, snd_delayed_effect_tick, game::sound::delayed_effect_tick)
VS2_GAME_FUNCTION(0x0C02EB68, snd_global_command, game::sound::global_command)
VS2_GAME_FUNCTION(0x0C02E956, snd_voice_command, game::sound::voice_command)
VS2_GAME_FUNCTION(0x0C0ED754, snd_object_update, game::sound::object_update)
VS2_GAME_FUNCTION(0x0C02EA96, snd_channel_command, game::sound::channel_command)
