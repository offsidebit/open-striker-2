// Starting a music track: load its sound bank and send the driver the command sequence that
// switches to it.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sound/functions.h"

namespace vs2::game::sound {
namespace {

// Meaning of the two driver commands not established; named by their numbers.
constexpr uint32_t kCommand1 = 0x70000001;         // sent with the stored byte below
constexpr uint32_t kCommand4 = 0x70000004;         // sent with -64 before the switch and 0 after it
constexpr int32_t kCommand4Before = -64;
constexpr uint32_t kCommand1Argument = 0x0C2DB4E1; // signed byte
constexpr int32_t kSecondPairArgument = 15;

constexpr int32_t kTrackCount = 517;
constexpr uint32_t kTrackEntries = 0x0C1A17B0;     // one word per track, from track 2 on
constexpr int32_t kFirstTableTrack = 2;

void send_command_1() { call::sound_command(kCommand1, load<int8_t>(kCommand1Argument)); }

}  // namespace

// Resets the cues, and for a valid track loads its bank and starts it.
void snd_play_track(int32_t track) {
    GuestFrame frame(12);  // two saved registers and pr
    call::snd_cue_reset_7();
    if (track >= kTrackCount) return;
    call::sound_command(kCommand4, kCommand4Before);
    call::snd_send_global_10a4(0, 0);
    call::sound_bank_request(track);
    send_command_1();
    call::snd_send_global(load<uint32_t>(kTrackEntries + 4 * static_cast<uint32_t>(track - kFirstTableTrack)));
    call::snd_send_global_10a4(0, kSecondPairArgument);
    send_command_1();
    call::sound_command(kCommand4, 0);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C115FE4, snd_play_track, game::sound::snd_play_track)
