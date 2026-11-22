// Sound set-up selected by a 13-entry class table (util_lookup_byte_0c,
// 0C17AAF1): the class picks one of three sound banks and one of eight
// sounds, sent between two rounds of channel commands. The table's index is a
// byte the callers read from a record; what it identifies (most likely the
// venue) is not established.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

// snd_start_class_sounds: sends channel commands B and C with 0 and the pair (0, 0),
// then the bank and the sound of `index`'s class, then command B with 0, C
// with 127 and - as a tail call - the pair (0, 127).
void start_class_sounds(uint32_t index) {
    constexpr uint32_t kChannelsB = 0x0C1250F8;     // snd_broadcast_command_10a5(level)
    constexpr uint32_t kChannelsC = 0x0C12517E;     // snd_broadcast_command_a6(level)
    constexpr uint32_t kSendPair = 0x0C124EC4;      // snd_send_global_10a4(a, b)
    constexpr uint32_t kSendBank = 0x0C124FF4;      // snd_send_channels(bank)
    constexpr uint32_t kSendSound = 0x0C124F28;     // snd_send_global(sound)
    constexpr uint32_t kClassOf = 0x0C0FD11C;       // util_lookup_byte_0c(index) -> class 0..7
    constexpr int32_t kSilent = 0, kFull = 127;
    constexpr int32_t kBankFor0And1 = 442, kBankFor2And3 = 441, kBankOther = 440;
    constexpr int32_t kFirstSound = 509, kLastSound = 516;    // class 0..7; the last also for any other class
    {
        GuestFrame frame(16);    // r12, r13, pr and the byte argument
        store<uint8_t>(frame[0], static_cast<uint8_t>(index));
        call_game(kChannelsB, kSilent);
        call_game(kChannelsC, kSilent);
        call_game(kSendPair, 0, 0);
        const uint32_t key = static_cast<uint8_t>(load<int8_t>(frame[0]));
        const int32_t bank_class = call_game<int32_t>(kClassOf, key);
        int32_t bank = kBankOther;
        if (bank_class == 0 || bank_class == 1)
            bank = kBankFor0And1;
        else if (bank_class == 2 || bank_class == 3)
            bank = kBankFor2And3;
        call_game(kSendBank, bank);
        const int32_t sound_class = call_game<int32_t>(kClassOf, key);
        const int32_t sound = sound_class >= 0 && sound_class <= 7 ? kFirstSound + sound_class : kLastSound;
        call_game(kSendSound, sound);
        call_game(kChannelsB, kSilent);
        call_game(kChannelsC, kFull);
    }
    tail_call_game(kSendPair, kSilent, kFull);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C093D5E, snd_start_class_sounds, game::match::start_class_sounds)
