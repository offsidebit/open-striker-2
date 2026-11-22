// Sound channels and the sound command log.
//
// The log (shown by a debug screen) is a ring of 512 16-byte records at 0x0C362548 in which the game notes
// every sound command it sends: command word, resolved argument, three halfword parameters and the frame it
// was sent in. Around it: the per-frame bookkeeping, the twelve channel records at 0x0C362420 (which sound a
// channel holds and which commands it takes part in), and the helpers that send one command to every channel.
// Failures end in fatal_error, which is given the address the original was at as the error site.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

// Log ring.
constexpr uint32_t kRing = 0x0C362548;
constexpr uint32_t kRingWriteIndex = 0x0C364548;  // word: next record to write
constexpr uint32_t kRingIndexMask = 511;
constexpr uint32_t kRecordShift = 4;              // 16-byte records
constexpr uint16_t kNoParam = 0xFFFF;

// Sound ids.
constexpr uint32_t kFrameCounter = 0x0C36241C;          // word: incremented once per frame
constexpr uint32_t kSoundCount = 0x0C3624F0;            // word: highest sound id with a table entry
constexpr uint32_t kArgumentTablePointer = 0x0C3624E4;  // word: address of a word per sound id
constexpr uint32_t kLastFrameTablePointer = 0x0C3624EC; // word: address of a word per sound id (frame last sent)
constexpr int32_t kFirstDriverCommand = 0x70000000;     // ids from here up are driver commands, logged as they are
constexpr uint32_t kUnknownArgument = 0xFFFFFFFF;
constexpr uint32_t kExcludedArgumentBits = 0xA8;        // arguments with all of these bits set are never sent

// Per-frame command counting.
constexpr uint32_t kCommandsThisFrame = 0x0C1AA880;  // word: reset every frame
constexpr uint32_t kCommandsPeak = 0x0C1AA87C;       // word: highest count seen
constexpr int32_t kCommandsWarnAbove = 12;
constexpr uint32_t kDebugTextPosition = 0x0C027FB0;  // debug text cursor (column, row)
constexpr uint32_t kDebugPrint = 0x0C028050;         // printf-style; every argument on the stack
constexpr uint32_t kWarningColumn = 10, kWarningRow = 10;
constexpr uint32_t kWarningFormat = 0x0C18A348;      // "SOUND WARNING: %d %d"

// Game functions used here.
constexpr uint32_t kVoiceCommand = 0x0C02E956;       // snd_voice_command(voice, code, value)
constexpr uint32_t kChannelCommand = 0x0C02EA96;     // snd_channel_command(channel, code, value)
constexpr uint32_t kGlobalCommand = 0x0C02EB68;      // snd_global_command(channel, code, value)
constexpr uint32_t kSlotStart = 0x0C02E4B0;          // (bank buffer, channel), non-zero on failure
constexpr uint32_t kSlotStop = 0x0C02E82C;           // (channel), non-zero on failure
constexpr uint32_t kAssetLoad = 0x0C122F6C;          // asset_load(id, destination), non-zero on failure
constexpr uint32_t kLogFull = 0x0C12422A;            // the full logger; its fifth argument is on the stack
constexpr uint32_t kFatalError = 0x0C10D9EC;         // fatal_error(site, code)
constexpr uint32_t kChannelRelease = 0x0C124834;
constexpr uint32_t kBroadcast10A5 = 0x0C1250F8;
constexpr uint32_t kBroadcastA6 = 0x0C12517E;
constexpr uint32_t kBankBufferPointer = 0x0C362544;  // word: where sound banks are loaded

// Channel records.
constexpr uint32_t kChannels = 0x0C362420;
constexpr int32_t kChannelCount = 12;
constexpr uint32_t kChannelShift = 4;                // 16-byte records
constexpr uint32_t kChannelFlagsFirst = 5;           // bytes +5..+10: one per flag bit below
constexpr uint32_t kChannelFlagsLast = 10;
// Flag bits of channel_load_sound, in the order of the bytes +5..+10.
constexpr uint32_t kChannelFlagBits[] = {8, 4, 2, 64, 32, 1};

constexpr uint32_t kGlobalCode = 0x10A4;
constexpr uint32_t kSoundGlobalCode = 0xA4;
constexpr uint32_t kSoundChannelCode = 0xA5;
constexpr uint32_t kLogGlobal10A4 = 0x7000000F;
constexpr uint32_t kLogSoundGlobal = 0x7000000E;
constexpr uint32_t kLogSoundChannels = 0x70000011;
constexpr uint32_t kLogLoad = 0x7F000000;            // ORed with the sound id; parameter A 1 = loaded, 2 = released

// A 16-byte record of the log ring.
class LogRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_command(uint32_t v) const { store<uint32_t>(at(0), v); }     // command (or sound id)
    void set_argument(uint32_t v) const { store<uint32_t>(at(4), v); }    // resolved argument
    void set_param_a(uint16_t v) const { store<uint16_t>(at(8), v); }
    void set_param_b(uint16_t v) const { store<uint16_t>(at(10), v); }
    void set_param_c(uint16_t v) const { store<uint16_t>(at(12), v); }
    void set_frame(uint16_t v) const { store<uint16_t>(at(14), v); }      // frame counter at the time
};

// A 16-byte channel record.
class ChannelRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t sound() const { return load<uint32_t>(at(0)); }  // sound loaded in the channel, -1 when free
    void set_sound(uint32_t v) const { store<uint32_t>(at(0), v); }
    int32_t in_use() const { return load<int8_t>(at(4)); }
    void set_in_use(uint8_t v) const { store<uint8_t>(at(4), v); }
    void set_flag_byte(uint32_t index, uint8_t v) const { store<uint8_t>(at(kChannelFlagsFirst + index), v); }
    void clear_byte(uint32_t offset) const { store<uint8_t>(at(offset), 0); }  // +4..+10 on release
    int32_t stop_voice_13() const { return load<int8_t>(at(5)); }  // on release, voice command 0x1300A0
    int32_t stop_voice_12() const { return load<int8_t>(at(6)); }  // on release, voice command 0x1200A0
    int32_t broadcasts() const { return load<int8_t>(at(8)); }  // takes part in the broadcasts (reset on release)
    int32_t stop_voice_11() const { return load<int8_t>(at(9)); }  // on release, voice command 0x1100A0
};

LogRecord record() { return LogRecord(kRing + (load<uint32_t>(kRingWriteIndex) << kRecordShift)); }
ChannelRecord channel_record(uint32_t channel) { return ChannelRecord(kChannels + (channel << kChannelShift)); }
uint32_t sound_argument(uint32_t id) { return load<uint32_t>(load<uint32_t>(kArgumentTablePointer) + id * 4); }
uint32_t last_frame_slot(uint32_t id) { return load<uint32_t>(kLastFrameTablePointer) + id * 4; }

// The full logger, with its fifth argument (parameter B) pushed on the stack as the original does.
uint32_t log_full(uint32_t command, uint32_t argument, uint32_t paramA, uint32_t paramC, uint32_t paramB) {
    GuestFrame stackArgument(4);
    store<uint32_t>(stackArgument[0], paramB);
    return call_game<uint32_t>(kLogFull, command, argument, paramA, paramC);
}

// A sound id may be sent when it has a table entry whose argument is a plain non-negative value, not all of
// the excluded bits are set, and it has not been sent in this frame yet.
bool sound_sendable(int32_t id) {
    if (id < 0 || id > load<int32_t>(kSoundCount)) return false;
    const uint32_t slot = static_cast<uint32_t>(id);
    if (static_cast<int32_t>(sound_argument(slot)) < 0) return false;
    if (static_cast<int32_t>(sound_argument(slot)) >= kFirstDriverCommand) return false;
    if ((sound_argument(slot) & kExcludedArgumentBits) == kExcludedArgumentBits) return false;
    return load<uint32_t>(last_frame_slot(slot)) != load<uint32_t>(kFrameCounter);
}

void mark_sent_this_frame(uint32_t id) { store<uint32_t>(last_frame_slot(id), load<uint32_t>(kFrameCounter)); }

// Sends `code` with `value` to every channel in use that takes part in broadcasts and logs each send; any
// failure ends in fatal_error. The original keeps seven registers and its return address on the stack.
void broadcast(uint32_t value, uint32_t log_command, uint32_t code, uint32_t error_code, uint32_t error_site) {
    constexpr uint32_t kSavedBytes = 32;
    uint32_t errors = 0;
    {
        GuestFrame frame(kSavedBytes);
        for (uint32_t channel = 0; static_cast<int32_t>(channel) < kChannelCount; ++channel) {
            const ChannelRecord entry = channel_record(channel);
            if (entry.in_use() == 0) continue;
            if (entry.broadcasts() == 0) continue;
            errors |= call_game<uint32_t>(kChannelCommand, channel, code, value);
            log_full(log_command, code, value, channel, errors);
        }
    }
    if (errors != 0) call_game<void>(kFatalError, error_site, error_code);
}

// Release step: voice command `code` for the channel, logged with the command's result.
void stop_voice(uint32_t channel, uint32_t code) {
    const uint32_t result = call_game<uint32_t>(kVoiceCommand, channel, code, 0u);
    log_full(0, code, 0, channel, result);
}

}  // namespace

// Logs command `command` with parameter B `param` (A and C unused). Sound ids get their argument from the
// per-id table, driver commands log themselves, anything in between logs -1. The write index is re-read for
// every field, as in the original.
void log_command(uint32_t command, uint32_t param) {
    record().set_command(command);
    record().set_frame(load<uint16_t>(kFrameCounter));
    const LogRecord entry = record();
    const int32_t id = static_cast<int32_t>(command);
    if (id < load<int32_t>(kSoundCount)) {
        entry.set_argument(sound_argument(command));
    } else if (id >= kFirstDriverCommand) {
        entry.set_argument(command);
    } else {
        entry.set_argument(kUnknownArgument);
    }
    record().set_param_a(kNoParam);
    record().set_param_b(static_cast<uint16_t>(param));
    record().set_param_c(kNoParam);
    store<uint32_t>(kRingWriteIndex, (load<uint32_t>(kRingWriteIndex) + 1) & kRingIndexMask);
}

// The full logger: command `command` with parameters A, B (the stack argument) and C. Sound ids get their
// argument from the per-id table, driver commands log `argument`, anything in between logs -1. Returns
// `paramC`, which is what the original leaves in its result register.
uint32_t log_command_full(uint32_t command, uint32_t argument, uint32_t paramA, uint32_t paramC) {
    const uint32_t paramB = stack_argument(0);
    record().set_command(command);
    record().set_frame(load<uint16_t>(kFrameCounter));
    const LogRecord entry = record();
    const int32_t id = static_cast<int32_t>(command);
    if (id < load<int32_t>(kSoundCount)) {
        entry.set_argument(sound_argument(command));
    } else if (id >= kFirstDriverCommand) {
        entry.set_argument(argument);
    } else {
        entry.set_argument(kUnknownArgument);
    }
    record().set_param_a(static_cast<uint16_t>(paramA));
    record().set_param_b(static_cast<uint16_t>(paramB));
    record().set_param_c(static_cast<uint16_t>(paramC));
    store<uint32_t>(kRingWriteIndex, (load<uint32_t>(kRingWriteIndex) + 1) & kRingIndexMask);
    return paramC;
}

// Once a frame: advances the frame counter, tracks the peak number of commands sent in one frame (printing a
// debug warning while it is above 12) and resets this frame's count.
void command_frame_tick() {
    constexpr uint32_t kSavedBytes = 12;
    GuestFrame frame(kSavedBytes);
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    const int32_t count = load<int32_t>(kCommandsThisFrame);
    if (load<int32_t>(kCommandsPeak) < count) store<int32_t>(kCommandsPeak, count);
    if (load<int32_t>(kCommandsPeak) > kCommandsWarnAbove) {
        call_game<void>(kDebugTextPosition, kWarningColumn, kWarningRow);
        GuestFrame arguments(12);
        store<uint32_t>(arguments[8], load<uint32_t>(kCommandsThisFrame));
        store<uint32_t>(arguments[4], load<uint32_t>(kCommandsPeak));
        store<uint32_t>(arguments[0], kWarningFormat);
        call_game<void>(kDebugPrint);
    }
    store<uint32_t>(kCommandsThisFrame, 0);
}

// Loads sound `sound` into channel `channel` (releasing what the channel held), sets the channel's flag bytes
// from `flags` and logs it. 0 on success, 2 if the channel already holds the sound, 1 if the bank could not
// be loaded (after reporting a fatal error), 3 if the slot could not be started.
int channel_load_sound(uint32_t sound, uint32_t channel, uint32_t flags) {
    constexpr uint32_t kSavedBytes = 20;
    constexpr uint32_t kSiteAfterLoad = 0x0C124760;
    constexpr uint32_t kErrorLoad = 146;
    GuestFrame frame(kSavedBytes);
    const ChannelRecord entry = channel_record(channel);
    if (entry.sound() == sound) return 2;
    if (entry.in_use() != 0) call_game<void>(kChannelRelease, channel);
    if (call_game<uint32_t>(kAssetLoad, sound, load<uint32_t>(kBankBufferPointer)) != 0) {
        call_game<void>(kFatalError, kSiteAfterLoad, kErrorLoad);
        return 1;
    }
    if (call_game<uint32_t>(kSlotStart, load<uint32_t>(kBankBufferPointer), channel) != 0) return 3;
    entry.set_sound(sound);
    entry.set_in_use(1);
    for (uint32_t i = 0; i < sizeof kChannelFlagBits / sizeof kChannelFlagBits[0]; ++i) {
        entry.set_flag_byte(i, (flags & kChannelFlagBits[i]) != 0 ? 1 : 0);
    }
    log_full(kLogLoad | sound, 1, channel, channel, channel);
    return 0;
}

// Releases a channel: for a channel in use, sends the stop commands its flags ask for and stops its slot
// (a failure there ends in fatal_error); then frees the record and logs the release.
void channel_release(uint32_t channel) {
    constexpr uint32_t kSavedBytes = 20;
    constexpr uint32_t kSiteAfterStop = 0x0C1248F2;
    constexpr uint32_t kErrorStop = 148;
    {
        GuestFrame frame(kSavedBytes);
        bool failed = false;
        if (channel_record(channel).in_use() != 0) {
            // The original tests the in-use byte a second time before the stop commands.
            if (channel_record(channel).in_use() != 0) {
                if (channel_record(channel).stop_voice_13() != 0) stop_voice(channel, 0x001300A0);
                if (channel_record(channel).stop_voice_11() != 0) stop_voice(channel, 0x001100A0);
                if (channel_record(channel).broadcasts() != 0) {
                    call_game<void>(kBroadcast10A5, 0u);
                    call_game<void>(kBroadcastA6, 0u);
                }
                if (channel_record(channel).stop_voice_12() != 0) stop_voice(channel, 0x001200A0);
            }
            failed = call_game<uint32_t>(kSlotStop, channel) != 0;
        }
        if (!failed) {
            const ChannelRecord entry = channel_record(channel);
            entry.set_sound(0xFFFFFFFF);
            for (uint32_t offset = 4; offset <= kChannelFlagsLast; ++offset) {
                entry.clear_byte(offset);
            }
            log_full(kLogLoad, 2, channel, channel, channel);
            return;
        }
    }
    tail_call_game<void>(kFatalError, kSiteAfterStop, kErrorStop);  // a tail jump in the original
}

// Sends global command 0x10A4 to `channel` with `value` and logs it (with the send's result as parameter B).
// Returns what the logger leaves in the result register.
uint32_t send_global_10a4(uint32_t channel, uint32_t value) {
    constexpr uint32_t kFrameBytes = 12;  // return address + two locals (channel, value)
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], channel);
    store<uint32_t>(frame[4], value);
    const uint32_t result = call_game<uint32_t>(kGlobalCommand, channel, kGlobalCode, value);
    return log_full(kLogGlobal10A4, kGlobalCode, value, channel, result);
}

// Sends sound `id` as global command 0xA4 (at most once per frame) and logs it; the log's parameter C is the
// address of the stacked parameter B, as the original passes it. A failure ends in fatal_error.
void sound_send_global(int32_t id) {
    constexpr uint32_t kSavedBytes = 16;
    constexpr uint32_t kSiteAfterLog = 0x0C124F9A;
    constexpr uint32_t kError = 150;
    const uint32_t slot = static_cast<uint32_t>(id);
    {
        GuestFrame frame(kSavedBytes);
        if (!sound_sendable(id)) return;
        const uint32_t result = call_game<uint32_t>(kGlobalCommand, 0u, kSoundGlobalCode, sound_argument(slot));
        {
            GuestFrame stackArgument(4);
            store<uint32_t>(stackArgument[0], result);
            call_game<void>(kLogFull, kLogSoundGlobal, kSoundGlobalCode, sound_argument(slot), stackArgument[0]);
        }
        if (result == 0) {
            mark_sent_this_frame(slot);
            return;
        }
    }
    tail_call_game<void>(kFatalError, kSiteAfterLog, kError);  // a tail jump in the original
}

// Sends sound `id` as channel command 0xA5 to every channel in use that takes part in broadcasts (at most once
// per frame), logging each send. A failure ends in fatal_error.
void sound_send_channels(int32_t id) {
    constexpr uint32_t kSavedBytes = 32;
    constexpr uint32_t kSiteAfterLog = 0x0C12508A;
    constexpr uint32_t kError = 151;
    const uint32_t slot = static_cast<uint32_t>(id);
    uint32_t errors = 0;
    {
        GuestFrame frame(kSavedBytes);
        if (!sound_sendable(id)) return;
        for (uint32_t channel = 0; static_cast<int32_t>(channel) < kChannelCount; ++channel) {
            const ChannelRecord entry = channel_record(channel);
            if (entry.in_use() == 0) continue;
            if (entry.broadcasts() == 0) continue;
            errors |= call_game<uint32_t>(kChannelCommand, channel, kSoundChannelCode, sound_argument(slot));
            log_full(kLogSoundChannels, kSoundChannelCode, sound_argument(slot), channel, errors);
        }
        if (errors == 0) {
            mark_sent_this_frame(slot);
            return;
        }
    }
    tail_call_game<void>(kFatalError, kSiteAfterLog, kError);  // a tail jump in the original
}

// Channel command 0x10A5 with `value` to every channel in use that takes part in broadcasts (error 152).
void broadcast_10a5(uint32_t value) {
    constexpr uint32_t kLogCommand = 0x70000012, kCode = 0x10A5, kError = 152, kSiteAfterLog = 0x0C125144;
    broadcast(value, kLogCommand, kCode, kError, kSiteAfterLog);
}

// Channel command 0xA6 with `value` to the same channels (error 153).
void broadcast_a6(uint32_t value) {
    constexpr uint32_t kLogCommand = 0x70000013, kCode = 0xA6, kError = 153, kSiteAfterLog = 0x0C1251CA;
    broadcast(value, kLogCommand, kCode, kError, kSiteAfterLog);
}

namespace {

// sound_command's tables and codes.
constexpr uint32_t kCommandLastFrame = 0x0C3624F4;  // word per command index: frame it last ran in
constexpr uint32_t kCommandCount = 14;
constexpr uint32_t kRepeatableA = 1, kRepeatableB = 4;  // indices that may run several times per frame
constexpr int32_t kStackLimit = 0x70000014;

// Voice command codes (the driver's per-voice commands; their meaning is not known beyond the channel flags they
// are sent for).
constexpr uint32_t kVoiceCode11 = 0x1100A0, kVoiceCode12 = 0x1200A0, kVoiceCode13 = 0x1300A0;
constexpr uint32_t kVoiceCode4 = 0x400A0;  // sent once to voice 0 after command 0 has run over all voices
constexpr uint32_t kCode04A0 = 0x4A0, kCode05A0 = 0x5A0, kCode10A0 = 0x10A0, kCode11A0 = 0x11A0;
constexpr uint32_t kCode02A0 = 0x2A0, kCode03A0 = 0x3A0, kCode09A0 = 0x9A0, kCode0AA0 = 0xAA0;

// Voice command `code` with `value` to `voice`, logged under `command` with `logged` and the command's result.
void voice_command_logged(uint32_t command, uint32_t voice, uint32_t code, uint32_t value, uint32_t logged) {
    const uint32_t result = call_game<uint32_t>(kVoiceCommand, voice, code, value);
    log_full(command, code, logged, voice, result);
}

void voice_command_logged(uint32_t command, uint32_t voice, uint32_t code, uint32_t value) {
    voice_command_logged(command, voice, code, value, value);
}

void broadcast_off() {
    call_game<void>(kBroadcast10A5, 0u);
    call_game<void>(kBroadcastA6, 0u);
}

}  // namespace

// Driver-level sound command 0x7000_00nn (nn < 14) with `value`: sends a voice command to every voice whose
// channel is in use and carries the flag the command selects (or to all voices), logging each send. Each command
// index runs once per frame, except 1 and 4.
//
// The original's range test is made on its stack pointer, not on the command (it is `cmp/pz r15` and
// `cmp/ge r2,r15` in the binary); it is mirrored on the guest stack pointer of the same frame.
void sound_command(uint32_t command, int32_t value) {
    GuestFrame frame(36);  // seven saved registers, the return address and one local word
    const int32_t stack = static_cast<int32_t>(frame[0]);
    if (!(stack >= 0) || stack >= kStackLimit) return;

    const uint32_t index = command & 0xFFFF;
    const uint32_t last_frame = kCommandLastFrame + 4 * index;
    const uint32_t frame_number = load<uint32_t>(kFrameCounter);
    if (index != kRepeatableA && index != kRepeatableB && load<uint32_t>(last_frame) == frame_number) return;
    store<uint32_t>(last_frame, frame_number);
    if (index >= kCommandCount) return;

    const uint32_t argument = static_cast<uint32_t>(value);
    const uint32_t voices = static_cast<uint32_t>(kChannelCount);
    switch (index) {
        case 0:  // every voice in use: all three voice flags and the broadcasts, then voice 0 once more
            for (uint32_t voice = 0; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0) continue;
                if (channel.stop_voice_13() != 0) voice_command_logged(command, voice, kVoiceCode13, 0);
                if (channel.stop_voice_11() != 0) voice_command_logged(command, voice, kVoiceCode11, 0);
                if (channel.broadcasts() != 0) broadcast_off();
                if (channel.stop_voice_12() != 0) voice_command_logged(command, voice, kVoiceCode12, 0);
            }
            // Sent to voice 0 but logged with the loop's final voice number.
            log_full(command, kVoiceCode4, 0, voices, call_game<uint32_t>(kVoiceCommand, 0u, kVoiceCode4, 0u));
            break;
        case 1:
        case 4:
        case 7: {
            const uint32_t code = index == 1 ? kCode04A0 : index == 4 ? kCode05A0 : kVoiceCode12;
            const uint32_t sent = index == 7 ? 0 : argument;
            for (uint32_t voice = 0; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0 || channel.stop_voice_12() == 0) continue;
                voice_command_logged(command, voice, code, sent);
            }
            break;
        }
        case 2:
        case 5:
            for (uint32_t voice = 0; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0 || channel.stop_voice_13() == 0) continue;
                voice_command_logged(command, voice, index == 2 ? kCode10A0 : kCode11A0, argument);
            }
            break;
        case 3:
        case 6:
            for (uint32_t voice = 0; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0 || channel.stop_voice_11() == 0) continue;
                voice_command_logged(command, voice, index == 3 ? kCode10A0 : kCode11A0, argument);
            }
            break;
        case 8:  // starts at voice 1
            for (uint32_t voice = 1; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0) continue;
                if (channel.stop_voice_13() != 0) voice_command_logged(command, voice, kVoiceCode13, 0);
                if (channel.broadcasts() != 0) broadcast_off();
            }
            break;
        case 9:
            for (uint32_t voice = 0; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0) continue;
                if (channel.stop_voice_11() != 0) voice_command_logged(command, voice, kVoiceCode11, 0);
                if (channel.broadcasts() != 0) broadcast_off();
            }
            break;
        case 10:
        case 11:  // every voice, in use or not
            for (uint32_t voice = 0; voice < voices; ++voice) {
                voice_command_logged(command, voice, index == 10 ? kCode02A0 : kCode03A0, 0);
            }
            break;
        case 12:
        case 13: {
            // Command 12 sends a quarter of the value (arithmetic shift) but logs the value itself.
            const uint32_t sent = index == 12 ? static_cast<uint32_t>(value >> 2) : argument;
            for (uint32_t voice = 0; voice < voices; ++voice) {
                const ChannelRecord channel = channel_record(voice);
                if (channel.in_use() == 0) continue;
                if (channel.stop_voice_12() == 0 && channel.stop_voice_11() == 0) continue;
                voice_command_logged(command, voice, index == 12 ? kCode0AA0 : kCode09A0, sent, argument);
            }
            break;
        }
    }
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C1241AC, snd_log_command, game::sound::log_command)
VS2_GAME_FUNCTION(0x0C12422A, snd_log_command_3p, game::sound::log_command_full)
VS2_GAME_FUNCTION(0x0C124672, snd_command_frame_tick, game::sound::command_frame_tick)
VS2_GAME_FUNCTION(0x0C1246BC, snd_channel_load_sound, game::sound::channel_load_sound)
VS2_GAME_FUNCTION(0x0C124834, snd_channel_release, game::sound::channel_release)
VS2_GAME_FUNCTION(0x0C124EC4, snd_send_global_10a4, game::sound::send_global_10a4)
VS2_GAME_FUNCTION(0x0C124F28, snd_send_global, game::sound::sound_send_global)
VS2_GAME_FUNCTION(0x0C124FF4, snd_send_channels, game::sound::sound_send_channels)
VS2_GAME_FUNCTION(0x0C1250F8, snd_broadcast_command_10a5, game::sound::broadcast_10a5)
VS2_GAME_FUNCTION(0x0C12517E, snd_broadcast_command_a6, game::sound::broadcast_a6)
VS2_GAME_FUNCTION(0x0C124A2C, sound_command, game::sound::sound_command)
