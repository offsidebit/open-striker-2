// The sound cue of a player slot.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kPlaySeCommand2 = 0x0C11603E;   // snd_play_se_command_2(sound)
constexpr uint32_t kPlaySeCommand3 = 0x0C116052;   // snd_play_se_command_3(sound)

// The slot's 36-byte entry in the list at +36 of the context's +12 record.
uint32_t slot_entry(ContextPointer context, uint32_t slot) {
    constexpr uint32_t kEntryBytes = 36;
    return load<uint32_t>(context.address + 12) + kEntryBytes + kEntryBytes * slot;
}

}  // namespace

// hud_play_se_command_pair: picks the cue of slot `slot`. With the entry's state byte (+8) at 37 and the slot's word
// at 0C2C023C at 1: sound 151. Else, with the slot's byte at `record` + 30 + slot at 38: 94 when the entry's flags
// (+28) have bit 8, else 120 when they have bit 6. Else, when the state byte is not 37 and the entry's word at +20 is
// 1: 150. Those play through command 3; otherwise sounds 285 and 286 play through command 2 (the second as a tail
// call).
void play_slot_sound_cue(uint32_t record, uint32_t slot, ContextPointer context) {
    constexpr int8_t kStateCued = 37;
    constexpr int8_t kRecordCued = 38;
    constexpr uint32_t kSlotWords = 0x0C2C023C;
    constexpr uint32_t kFlagA = 0x100, kFlagB = 0x40;
    constexpr uint32_t kSoundA = 151, kSoundB = 94, kSoundC = 120, kSoundD = 150, kSoundE = 285, kSoundF = 286;
    uint32_t sound = 0;
    bool command3 = false;
    {
        GuestFrame frame(8);   // saved r13 and pr
        if (load<int8_t>(slot_entry(context, slot) + 8) == kStateCued && load<uint32_t>(kSlotWords + 4 * slot) == 1) {
            sound = kSoundA;
            command3 = true;
        } else {
            if (load<int8_t>(slot + record + 30) == kRecordCued) {
                if ((load<uint32_t>(slot_entry(context, slot) + 28) & kFlagA) != 0) {
                    sound = kSoundB;
                    command3 = true;
                } else if (load<int8_t>(slot + record + 30) == kRecordCued &&
                           (load<uint32_t>(slot_entry(context, slot) + 28) & kFlagB) != 0) {
                    sound = kSoundC;
                    command3 = true;
                }
            }
            if (!command3) {
                const uint32_t entry = slot_entry(context, slot);
                if (load<int8_t>(entry + 8) != kStateCued && load<uint32_t>(entry + 20) == 1) {
                    sound = kSoundD;
                    command3 = true;
                }
            }
        }
        if (command3) {
            call_game(kPlaySeCommand3, sound);
            return;
        }
        call_game(kPlaySeCommand2, kSoundE);
    }
    tail_call_game(kPlaySeCommand2, kSoundF);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C107A9A, hud_play_se_command_pair, game::hud::play_slot_sound_cue)
