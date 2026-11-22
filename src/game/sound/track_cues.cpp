// Sound requests with a cue: a bank request that arms the cue timer for two sounds, and a track start that first
// sends the track's own command before switching to it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

constexpr uint32_t kResetCues = 0x0C115F6A;        // snd_cue_reset_7()
constexpr uint32_t kPlayTrack = 0x0C115FE4;        // snd_play_track(track)
constexpr uint32_t kBankRequest = 0x0C124964;      // sound_bank_request(bank)
constexpr uint32_t kSoundCommand = 0x0C124A2C;     // sound_command(0x7000xxxx, argument)
constexpr uint32_t kSendPair = 0x0C124EC4;         // (a, b): global command 0x10A4, then command 0x7000000F
constexpr uint32_t kCheckedCommand = 0x0C124F28;   // (index): command for a table entry, range checked

constexpr uint32_t kCueEnabled = 0x0C2CB0CC;       // s16: non-zero while sound cues are in use
constexpr uint32_t kCueTimer = 0x0C362298;         // word

// Two sounds arm the cue timer with their own length.
constexpr int32_t kCuedSoundShort = 103, kCuedSoundLong = 105;
constexpr int32_t kCueShort = 36, kCueLong = 72;

constexpr uint32_t kCommand1 = 0x70000001;         // sent with the stored byte below (meaning not established)
constexpr uint32_t kCommand1Argument = 0x0C2DB4E1; // signed byte
constexpr int32_t kSecondPairArgument = 15;
constexpr int32_t kTrackCount = 517;
constexpr uint32_t kTrackEntries = 0x0C1A17B0;     // one word per track, from track 2 on
constexpr int32_t kFirstTableTrack = 2;

}  // namespace

// snd_bank_request_cued @0C115EF2: with cues disabled only clears the cue timer; otherwise arms it for the two cued
// sounds and requests the bank.
void bank_request_cued(int32_t sound) {
    if (load<int16_t>(kCueEnabled) == 0) {
        store<uint32_t>(kCueTimer, 0);
        return;
    }
    if (sound == kCuedSoundShort || sound == kCuedSoundLong) {
        store<int32_t>(kCueTimer, sound == kCuedSoundLong ? kCueLong : kCueShort);
    }
    tail_call_game(kBankRequest, sound);
}

// snd_play_track_global @0C116066: resets the cues and, for a valid track, sends its table command first and then
// starts it through snd_play_track (which resets the cues again).
void play_track_global(int32_t track) {
    {
        GuestFrame frame(8);   // r13, pr
        call_game(kResetCues);
        if (track >= kTrackCount) return;
        call_game(kCheckedCommand, load<uint32_t>(kTrackEntries + 4 * static_cast<uint32_t>(track - kFirstTableTrack)));
        call_game(kSendPair, 0, kSecondPairArgument);
        call_game(kSoundCommand, kCommand1, load<int8_t>(kCommand1Argument));
    }
    tail_call_game(kPlayTrack, track);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C115EF2, snd_bank_request_cued, game::sound::bank_request_cued)
VS2_GAME_FUNCTION(0x0C116066, snd_play_track_global, game::sound::play_track_global)
