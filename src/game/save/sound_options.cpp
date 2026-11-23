// The sound options screen (stereo / mono, volumes) plays the music track, sound effect or voice its cursor is on.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

// input_button_4_free(pad) -> 1 when button bit 2 of `pad` (either pad for a number above 1) is pressed and not
// blocked. It tests the control record that is the caller's current object (r14), which passes through unchanged.
constexpr uint32_t kButtonFree = 0x0C1157E0;
constexpr uint32_t kWaitModeGet = 0x0C1230DA;   // asset_wait_mode_get() -> the asset loader's wait mode
constexpr uint32_t kWaitModeSet = 0x0C1230E0;   // asset_wait_mode_set(mode)
constexpr int32_t kPlainWaits = -2;
constexpr uint32_t kLoadSound = 0x0C1246BC;     // snd_channel_load_sound(sound, channel, flags)
constexpr uint32_t kPlayTrack = 0x0C115FE4;     // snd_play_track(track)
constexpr uint32_t kCueCommand8 = 0x0C115F4A;   // snd_cue_cmd_8()
constexpr uint32_t kStopAll = 0x0C115F5A;       // snd_send_stop_all()
constexpr uint32_t kPlayEffect = 0x0C11603E;    // snd_play_se_command_2(effect)
constexpr uint32_t kPlayVoice = 0x0C116052;     // snd_play_se_command_3(voice)

constexpr uint32_t kTrackSounds = 0x0C1A07A4;   // u32 per track: the sound holding it
constexpr uint32_t kVoiceSounds = 0x0C1A00F4;   // u32 per voice from kFirstListedVoice on: the sound holding it

constexpr uint32_t kKindTrack = 0, kKindEffect = 1, kKindVoice = 2;

// A music track: its sound goes to channel 10, and the track number is the entry plus 2.
void play_track_entry(int32_t index) {
    constexpr uint32_t kChannel = 10, kFlags = 4;
    constexpr int32_t kFirstTrack = 2;
    call_game(kLoadSound, load<uint32_t>(kTrackSounds + 4 * static_cast<uint32_t>(index)), kChannel, kFlags);
    call_game(kPlayTrack, index + kFirstTrack);
}

// A sound effect: one of four effect sounds by entry range (the first in channel 3, the others in channel 2), then
// effect number entry + 248.
void play_effect_entry(int32_t index) {
    constexpr uint32_t kFlags = 8;
    constexpr int32_t kFirstEffect = 248;
    uint32_t sound = 0, channel = 0;
    if (index < 50) {
        sound = 503;
        channel = 3;
    } else if (index < 54) {
        sound = 504;
        channel = 2;
    } else if (index < 58) {
        sound = 505;
        channel = 2;
    } else {
        sound = 506;
        channel = 2;
    }
    call_game(kLoadSound, sound, channel, kFlags);
    call_game(kCueCommand8);
    call_game(kPlayEffect, index + kFirstEffect);
}

// A voice: its sound by entry range (from entry 89 on, one sound per voice from a table) goes to channel 11; every
// sound is stopped, then voice number entry + 67 plays.
void play_voice_entry(int32_t index) {
    constexpr uint32_t kChannel = 11, kFlags = 32;
    constexpr int32_t kFirstListedVoice = 89;
    constexpr int32_t kFirstVoice = 67;
    uint32_t sound = 0;
    if (index < 20) {
        sound = 507;
    } else if (index < 86) {
        sound = 508;
    } else if (index < kFirstListedVoice) {
        sound = 510;
    } else {
        sound = load<uint32_t>(kVoiceSounds + 4 * static_cast<uint32_t>(index - kFirstListedVoice));
    }
    call_game(kLoadSound, sound, kChannel, kFlags);
    call_game(kStopAll);
    call_game(kPlayVoice, index + kFirstVoice);
}

}  // namespace

// When `pad` presses the play button, plays entry `index` of the given kind (0 music track, 1 sound effect,
// 2 voice; any other kind plays nothing) with the asset loader in plain-wait mode, and then restores its mode. The
// original keeps the kind and the saved mode in its frame and reads them back from there.
void play_sound_options_entry(int32_t index, uint32_t kind, uint32_t pad) {
    constexpr uint32_t kSavedModeSlot = 0, kKindSlot = 4;   // frame words
    uint32_t savedMode = 0;
    {
        GuestFrame frame(20);   // r13, r12, pr and two local words
        store<uint32_t>(frame[kKindSlot], kind);
        store<uint32_t>(frame[kSavedModeSlot], pad);
        if (call_game<uint32_t>(kButtonFree, pad) == 0) return;
        store<uint32_t>(frame[kSavedModeSlot], call_game<uint32_t>(kWaitModeGet));
        call_game(kWaitModeSet, kPlainWaits);
        switch (load<uint32_t>(frame[kKindSlot])) {
            case kKindTrack: play_track_entry(index); break;
            case kKindEffect: play_effect_entry(index); break;
            case kKindVoice: play_voice_entry(index); break;
            default: break;
        }
        savedMode = load<uint32_t>(frame[kSavedModeSlot]);
    }
    tail_call_game(kWaitModeSet, savedMode);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1124FE, save_sound_options_play_entry, game::save::play_sound_options_entry)
