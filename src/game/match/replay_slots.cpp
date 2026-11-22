// Replay playback: applying the recorded per-player state of a frame.
//
// The playback keeps per-player arrays (22 entries each) next to the frame
// globals that replay_read_kind1_record fills when it reads a recorded frame (the ball
// position at 0C29DD28, the +8 record's slot word - the player on the ball -
// at 0C29DD34 with a flag at 0C29DD3C, the world's owner word at 0C29DD38).
// match_replay_apply_players pushes the frame's three event words and re-applies every
// player whose recorded frame changed; sub_0c0d122c sets up a player's slot
// and, for an action of kind 12 or 16 whose contact point matches the ball,
// looks ahead for the frame in which the player gets the ball.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPlayers = 22;

// Per-player arrays (4 bytes per player unless noted).
constexpr uint32_t kEventWords = 0x0C29DD40;      // three u32: the frame's event-ring words
constexpr uint32_t kRecordedTime = 0x0C29DD4C;    // u16 in a u32
constexpr uint32_t kActionIndex = 0x0C29DDA4;     // index into the context's +0x38 action table
constexpr uint32_t kActionFlags = 0x0C29DDFC;
constexpr uint32_t kActionValue = 0x0C29DE54;     // float
constexpr uint32_t kActionRate = 0x0C29DEAC;      // float; 0 means the default rate
constexpr uint32_t kPresent = 0x0C29DF04;         // s8 per player
constexpr uint32_t kAppliedTime = 0x0C29DF1A;     // u16 per player

// Frame globals filled by the frame reader.
constexpr uint32_t kBallHeight = 0x0C29DD2C;      // float
constexpr uint32_t kFrameRecord8Slot = 0x0C29DD34;  // the player on the ball in the frame read
constexpr uint32_t kFrameOwnerValid = 0x0C29DD3C;
constexpr uint32_t kFrameLimit = 0x0C29E134;      // frames at or beyond it are not read

constexpr uint32_t kSetWords = 0x0C071FFC;        // match_event_set_words(ring, w0, w1, w2)
constexpr uint32_t kReadFrame = 0x0C0D09F8;       // replay_read_kind1_record(frame, 0)
constexpr uint32_t kSetSlot = 0x0C0DAE1E;         // player_set_part_values(player, flags, a, b, value, e (on the stack))
constexpr uint32_t kSetAnimation = 0x0C0DA4E0;    // player_anim_set_0c0da4e0(player, action, flags, value, rate)
constexpr uint32_t kApplySlot = 0x0C0D122C;       // match_replay_apply_slot(time, player index)

uint32_t per_player(uint32_t array, uint32_t index) { return array + 4 * index; }

// The compiler's unsigned-to-float conversion: converted as signed, then 2^32 added when the top bit is set.
float unsigned_to_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result = result + 0x1p32f;
    return result;
}

// Calls sub_0c0dae1e with its fifth argument pushed, as the original does.
void set_slot(uint32_t player, uint32_t flags, int32_t a, int32_t b, float value, int32_t e) {
    GuestFrame stackArgument(4);
    store<int32_t>(stackArgument[0], e);
    call_game(kSetSlot, player, flags, a, b, value);
}

}  // namespace

// match_replay_apply_slot: sets up player `index` for the recorded time `time`.
void apply_slot(ContextPointer context, uint32_t time, uint32_t index) {
    constexpr uint32_t kResetFlags = 0x80000000u;
    constexpr uint32_t kAction = 0x38;                 // context: table of action records
    constexpr uint32_t kActive = 24, kKind = 100, kLength = 116, kLimit = 96;    // action record fields
    constexpr uint32_t kContactPoints = 48, kPointSize = 12;                    // three floats per point
    constexpr uint32_t kPointIndex = 17;               // s8 of the player record
    constexpr uint32_t kKindA = 12, kKindB = 16;
    constexpr uint32_t kFlagsA = 0x04000000, kFlagsB = 0x02000000;
    constexpr float kDefaultRate = 0x1.999998p-4f;     // 0.1 (0x3DCCCCCC)
    constexpr float kContactTolerance = 0.5f;
    constexpr int32_t kMargin = 16;
    constexpr int32_t kLookAhead = 4;
    GuestFrame frame(44);    // r8..r13, fr15, pr and 12 bytes of locals

    const uint32_t player = MatchContext(context).player(index);
    const uint32_t actionIndex = load<uint32_t>(per_player(kActionIndex, index));
    const uint32_t action = load<uint32_t>(load<uint32_t>(context.address + kAction) + 4 * actionIndex);
    const float recordedRate = load<float>(per_player(kActionRate, index));
    const float rate = recordedRate == 0.0f ? kDefaultRate : recordedRate;
    set_slot(player, kResetFlags, 0, 0, 0.0f, 0);

    if (load<uint8_t>(action + kActive) != 1) return;
    const uint32_t kind = load<uint32_t>(action + kKind);
    if (kind != kKindA && kind != kKindB) return;
    const float length = load<float>(action + kLength);
    const int32_t whole = static_cast<int32_t>(op_ftrc(length));
    int32_t first = whole - kMargin;
    int32_t last = whole + kMargin;
    const int32_t start = static_cast<int32_t>(op_ftrc(length / rate) + time);
    if (start >= load<int32_t>(kFrameLimit)) return;
    call_game(kReadFrame, start, 0);

    // The ball must be within half a unit of the player's contact point
    // (its second coordinate); the difference becomes the slot's value.
    const int32_t point = load<int8_t>(player + kPointIndex);
    const uint32_t contact = action + kContactPoints + static_cast<uint32_t>(point) * kPointSize;
    const float offset = load<float>(kBallHeight) - load<float>(contact + 4);
    const float distance = 0.0f > offset ? -offset : offset;
    if (distance > kContactTolerance) return;

    for (int32_t ahead = 0;;) {
        if (ahead == kLookAhead) return;
        const int32_t frameIndex = start + ahead;
        if (frameIndex >= load<int32_t>(kFrameLimit)) return;
        call_game(kReadFrame, frameIndex, 0);
        if (load<uint32_t>(kFrameOwnerValid) != 0 && load<uint32_t>(kFrameRecord8Slot) == index) break;
        ++ahead;
        if (ahead > kLookAhead) break;
    }

    if (first < 0) first = 0;
    if (static_cast<float>(last) > load<float>(action + kLimit)) {
        last = static_cast<int32_t>(op_ftrc(load<float>(action + kLimit)));
    }
    const uint32_t flags = load<uint32_t>(action + kKind) == kKindA ? kFlagsA : kFlagsB;
    set_slot(player, flags, first, whole, offset, last);
}

// match_replay_apply_players: pushes the frame's event words into the ring and re-applies
// the players: every present player gets its recorded time; in mode 0 only
// those marked present whose applied time differs from `time` are re-applied.
// A re-applied player gets its slot (sub_0c0d122c) and its animation, with
// flag 0x50 set in mode 1 and bit 2 cleared there.
void apply_players(ContextPointer context, int32_t mode, uint32_t time) {
    constexpr uint32_t kRing = 0x04;
    constexpr uint32_t kTimeField = 44;
    constexpr uint32_t kModeFlags = 80, kModeClear = 4;
    GuestFrame frame(32);    // r8..r13, pr and the clear mask
    call_game(kSetWords, load<uint32_t>(context.address + kRing), load<uint32_t>(kEventWords),
              load<uint32_t>(kEventWords + 4), load<uint32_t>(kEventWords + 8));
    for (uint32_t index = 0; index < kPlayers; ++index) {
        const uint32_t player = MatchContext(context).player(index);
        if (load<uint32_t>(player) == 0) continue;
        store<uint32_t>(player + kTimeField, load<uint32_t>(per_player(kRecordedTime, index)) & 0xFFFF);
        if (mode == 0) {
            if (load<int8_t>(kPresent + index) == 0) continue;
            if ((load<uint16_t>(kAppliedTime + 2 * index) & 0xFFFFu) == time) continue;
        }
        const uint32_t setFlags = mode == 1 ? kModeFlags : 0;
        const uint32_t clearFlags = mode == 1 ? kModeClear : 0;
        store<uint16_t>(kAppliedTime + 2 * index, static_cast<uint16_t>(time));
        call_game(kApplySlot, time, index);
        const float rate = load<float>(per_player(kActionRate, index));
        const float value = load<float>(per_player(kActionValue, index));
        const uint32_t flags = (load<uint32_t>(per_player(kActionFlags, index)) | setFlags) & ~clearFlags;
        call_game(kSetAnimation, player, load<uint32_t>(per_player(kActionIndex, index)), flags, value, rate);
    }
}

// replay_read_player_frame: reads the per-player kind-2 records (taken every 4th frame) around the replayed `frame`, `fraction`
// (0..255) of a frame further on. A record holds a word per player (+0, 22 of them), a time byte per player (+88)
// and three event bytes (+110..+112).
//
// The event words become the three bytes times 256 - the first scaled by the applied rate (0C29E11C, in 1/256)
// and added to the leading halfword of the world's +0x389C record. For each player whose record is in use: when
// the current record marks the player (bit 7 of the word's top byte) with a sub-frame (bits 1..2) beyond the
// frame's position in its 4-frame period, the previous record is read instead. From it come the recorded time
// (time byte * 256), the action index (bits 3..12), the animation flags (from the low four bits), the rate (bits
// 23..27, / 15) and the value (bits 13..22, / 2). A player is present when the current record marks him at exactly
// this sub-frame; an unmarked player whose next record is unmarked too gets his time interpolated toward it.
void read_player_frame(ContextPointer context, int32_t frame, uint32_t fraction) {
    constexpr uint32_t kRecordAddress = 0x0C0D1B8C;   // replay_record_address(kind, frame)
    constexpr uint32_t kPlayerKind = 2;
    constexpr int32_t kRecordPeriod = 4;
    constexpr uint32_t kAppliedRate = 0x0C29E11C;     // s32, in 1/256
    constexpr uint32_t kWorldBallRecord = 0x389C;     // world (controller +4): record with a leading s16
    constexpr uint32_t kTimeBytes = 88, kEventBytes = 110;
    constexpr uint32_t kMarkedByte = 3;               // of a player's word: bit 7 marks the player
    constexpr uint32_t kSubFrameField = 0x0102;       // offset 1, width 2
    constexpr uint32_t kActionField = 0x030A;         // offset 3, width 10
    constexpr uint32_t kRateField = 0x1705;           // offset 23, width 5
    constexpr uint32_t kValueField = 0x0D0A;          // offset 13, width 10
    constexpr float kFractionScale = 256.0f, kRateScale = 256.0f, kPeriod = 4.0f;
    constexpr float kRateSteps = 15.0f, kValueSteps = 2.0f;
    constexpr uint32_t kFlagsPlain = 1, kFlagsBit3 = 3, kFlagsBit2 = 256, kFlagsBit1 = 4, kFlagsBit0 = 8;
    const auto marked = [](uint32_t word) { return (load<int8_t>(word + kMarkedByte) & 0x80) != 0; };
    // A signed byte times 256, as the original's shll8 of the sign-extended byte.
    const auto times_256 = [](uint32_t address) {
        return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))) << 8);
    };
    const auto time_byte = [&](uint32_t record, uint32_t index) { return times_256(record + kTimeBytes + index); };

    // Saved r8..r10, r12, r13, pr and three locals.
    GuestFrame guestFrame(36);
    const uint32_t previous = call_game<uint32_t>(kRecordAddress, kPlayerKind, frame - kRecordPeriod);
    const uint32_t current = call_game<uint32_t>(kRecordAddress, kPlayerKind, frame);
    const uint32_t next = call_game<uint32_t>(kRecordAddress, kPlayerKind, frame + kRecordPeriod);
    const uint32_t subFrame = static_cast<uint32_t>(frame) & 3;

    const float position = (static_cast<float>(static_cast<int32_t>(subFrame)) +
                            static_cast<float>(static_cast<int32_t>(fraction)) / kFractionScale) / kPeriod;
    const float rate = static_cast<float>(load<int32_t>(kAppliedRate)) / kRateScale;
    const int32_t firstEvent = times_256(current + kEventBytes);
    const uint32_t scaledFirst = op_ftrc(static_cast<float>(firstEvent) * rate);
    const uint32_t ballRecord = load<uint32_t>(load<uint32_t>(context.address + 4) + kWorldBallRecord);
    store<uint32_t>(kEventWords, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ballRecord))) + scaledFirst);
    store<int32_t>(kEventWords + 4, times_256(current + kEventBytes + 1));
    store<int32_t>(kEventWords + 8, times_256(current + kEventBytes + 2));

    for (uint32_t index = 0; index < kPlayers; ++index) {
        if (load<uint32_t>(MatchContext(context).player(index)) == 0) continue;
        uint32_t source = current;
        if (marked(current + 4 * index) && bitfield_extract_u32(current + 4 * index, kSubFrameField) > subFrame) {
            source = previous;
        }
        const uint32_t word = source + 4 * index;
        store<int32_t>(per_player(kRecordedTime, index), time_byte(source, index));
        store<uint32_t>(per_player(kActionIndex, index), bitfield_extract_u32(word, kActionField));
        uint32_t flags = (load<int8_t>(word) & 0x08) != 0 ? kFlagsBit3 : kFlagsPlain;
        if ((load<int8_t>(word) & 0x04) != 0) flags |= kFlagsBit2;
        if ((load<int8_t>(word) & 0x02) != 0) flags |= kFlagsBit1;
        if ((load<int8_t>(word) & 0x01) != 0) flags |= kFlagsBit0;
        store<uint32_t>(per_player(kActionFlags, index), flags);
        store<float>(per_player(kActionRate, index),
                     unsigned_to_float(bitfield_extract_u32(word, kRateField)) / kRateSteps);
        store<float>(per_player(kActionValue, index),
                     unsigned_to_float(bitfield_extract_u32(word, kValueField)) / kValueSteps);

        int8_t present = 0;
        if (marked(current + 4 * index)) {
            if (bitfield_extract_u32(current + 4 * index, kSubFrameField) == subFrame) present = 1;
        } else if (!marked(next + 4 * index)) {
            const int32_t from = time_byte(current, index);
            const int16_t span = static_cast<int16_t>(time_byte(next, index) - from);
            const uint32_t step = op_ftrc(static_cast<float>(span) * position);
            store<uint32_t>(per_player(kRecordedTime, index), step + static_cast<uint32_t>(from));
        }
        store<int8_t>(kPresent + index, present);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D122C, match_replay_apply_slot, game::match::apply_slot)
VS2_GAME_FUNCTION(0x0C0D113C, match_replay_apply_players, game::match::apply_players)
VS2_GAME_FUNCTION(0x0C0D0EF6, replay_read_player_frame, game::match::read_player_frame)
