// Starting a music track: load its sound bank and send the driver the command sequence that
// switches to it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

constexpr uint32_t kResetCues = 0x0C115F6A;        // snd_cue_reset_7()
constexpr uint32_t kSoundCommand = 0x0C124A2C;     // sound_command(0x7000xxxx, argument)
constexpr uint32_t kSendPair = 0x0C124EC4;         // (a, b): global command 0x10A4, then command 0x7000000F
constexpr uint32_t kBankRequest = 0x0C124964;      // sound_bank_request(bank)
constexpr uint32_t kCheckedCommand = 0x0C124F28;   // (index): command for a table entry, range checked

// Meaning of the two driver commands not established; named by their numbers.
constexpr uint32_t kCommand1 = 0x70000001;         // sent with the stored byte below
constexpr uint32_t kCommand4 = 0x70000004;         // sent with -64 before the switch and 0 after it
constexpr int32_t kCommand4Before = -64;
constexpr uint32_t kCommand1Argument = 0x0C2DB4E1; // signed byte
constexpr int32_t kSecondPairArgument = 15;

constexpr int32_t kTrackCount = 517;
constexpr uint32_t kTrackEntries = 0x0C1A17B0;     // one word per track, from track 2 on
constexpr int32_t kFirstTableTrack = 2;

void send_command_1() { call_game(kSoundCommand, kCommand1, load<int8_t>(kCommand1Argument)); }

}  // namespace

// Resets the cues, and for a valid track loads its bank and starts it.
void snd_play_track(int32_t track) {
    GuestFrame frame(12);  // two saved registers and pr
    call_game(kResetCues);
    if (track >= kTrackCount) return;
    call_game(kSoundCommand, kCommand4, kCommand4Before);
    call_game(kSendPair, 0, 0);
    call_game(kBankRequest, track);
    send_command_1();
    call_game(kCheckedCommand, load<uint32_t>(kTrackEntries + 4 * static_cast<uint32_t>(track - kFirstTableTrack)));
    call_game(kSendPair, 0, kSecondPairArgument);
    send_command_1();
    call_game(kSoundCommand, kCommand4, 0);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C115FE4, snd_play_track, game::sound::snd_play_track)
