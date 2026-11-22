// Replay capture: the records of kinds 1 to 4 (see replay.cpp for the block
// layout) - writing them while the match is recorded and reading them back for
// playback.
//
// Kind 4 (24 bytes, once per 16-frame block) packs one byte per player (22
// players) and one byte per team:
//
//     bit 5      bit 5 of the player's flags word (+0x18)
//     bit 6      bit 7 of that word
//     bit 7      bit 0 of byte +0x0F of the record the player points to at +0xD00
//     bits 0..4  low five bits of the player's byte +0x4CC
//     +22, +23   byte +0x0D of each team's player selected by the team's +0x308
//
// Players whose first word is zero (absent) are skipped both ways. Playback
// unpacks the bytes into per-player tables at 0C29E054 / 0C29E0AC / 0C29E104
// and the two team bytes into 0C29E11A / 0C29E11B. What the individual bits
// mean for the game is not established; they are named by position.
//
// Kinds 1 to 3 are described with their functions below.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReplayRecordAddress = 0x0C0D1B8C;    // replay_record_address(kind, frame)
constexpr uint32_t kKindTeams = 4;
constexpr uint32_t kPlayerCount = 22;
constexpr uint32_t kTeamBytes = 22;                       // offset of the two team bytes
constexpr uint32_t kTeamRecordOffset = 0x4C;              // controller: team record pointers
constexpr uint32_t kPlayerTableOffset = 0xC4;             // controller: player record pointers
constexpr uint32_t kFramesPerBlockMask = 0x0F;

// Playback tables.
constexpr uint32_t kPlaybackFlags = 0x0C29E054;           // u32 per player: 0x20 / 0x80 bits
constexpr uint32_t kPlaybackLowBits = 0x0C29E0AC;         // u32 per player: bits 0..4
constexpr uint32_t kPlaybackBit7 = 0x0C29E104;            // u8 per player: 0x80 or 0
constexpr uint32_t kPlaybackTeam = 0x0C29E11A;            // u8 per team

class ReplayPlayer : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t presence() const { return load<uint32_t>(at(0x00)); }   // zero: no player in this slot
    uint32_t flags() const { return load<uint32_t>(at(0x18)); }
    int8_t team_byte() const { return load<int8_t>(at(0x0D)); }
    int32_t word_2c() const { return load<int32_t>(at(0x2C)); }
    int16_t action() const { return load<int16_t>(at(0x44)); }         // index into the context's action table
    float x() const { return load<float>(at(0x470)); }
    float height() const { return load<float>(at(0x474)); }
    float z() const { return load<float>(at(0x478)); }
    float action_time() const { return load<float>(at(0x4A0)); }      // time within the current action
    float action_rate() const { return load<float>(at(0x4A8)); }
    // Record with a byte at +0x0F; its entry at +628 goes to ai_kind_height_difference.
    uint32_t linked() const { return load<uint32_t>(at(0xD00)); }
    int8_t low_bits() const { return load<int8_t>(at(0x4CC)); }
};

uint32_t player_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kPlayerTableOffset + 4 * index);
}

uint32_t team_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kTeamRecordOffset + 4 * index);
}

// ORs `bits` into the record byte, as the original does: read it back
// (sign-extended), OR, store the low byte.
void merge_byte(uint32_t address, int32_t bits) {
    store<uint8_t>(address, static_cast<uint8_t>(load<int8_t>(address) | bits));
}

}  // namespace

// replay_write_kind4_record: on the first frame of a block, writes the kind-4 record.
void replay_write_kind4_record(ContextPointer context, int32_t frame) {
    if ((static_cast<uint32_t>(frame) & kFramesPerBlockMask) != 0) return;
    // Saved r10..r13, pr and a word holding `frame`.
    GuestFrame stack(24);
    store<int32_t>(stack[0], frame);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindTeams, frame);

    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const ReplayPlayer player(player_at(context, i));
        if (player.presence() == 0) continue;
        const uint32_t entry = record + i;
        store<uint8_t>(entry, static_cast<uint8_t>(((player.flags() >> 5) & 1) << 5));
        merge_byte(entry, static_cast<int32_t>(((player.flags() >> 7) & 1) << 6));
        merge_byte(entry, static_cast<int32_t>(static_cast<uint32_t>(load<int8_t>(player.linked() + 0x0F)) << 7));
        merge_byte(entry, player.low_bits() & 0x1F);
    }

    for (uint32_t team = 0; team < 2; ++team) {
        const uint32_t selected = load<uint32_t>(team_at(context, team) + 0x308);
        const ReplayPlayer player(player_at(context, selected));
        store<int8_t>(record + kTeamBytes + team, player.team_byte());
    }
}

// replay_read_kind4_record: unpacks the kind-4 record of `frame` for playback.
// Returns the second team's selected word (the original leaves it in r0, and
// callers of its callers read r0).
uint32_t replay_read_kind4_record(ContextPointer context, int32_t frame) {
    // Saved r8..r13, pr and a word holding `frame`.
    GuestFrame stack(32);
    store<int32_t>(stack[0], frame);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindTeams, frame);

    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const ReplayPlayer player(player_at(context, i));
        if (player.presence() == 0) continue;
        const uint32_t entry = record + i;
        uint32_t flags = (load<uint8_t>(entry) & 0x20) != 0 ? 0x20 : 0;
        if ((load<uint8_t>(entry) & 0x40) != 0) flags |= 0x80;
        store<uint32_t>(kPlaybackFlags + 4 * i, flags);
        store<int8_t>(kPlaybackBit7 + i, static_cast<int8_t>(load<int8_t>(entry) & 0x80));
        store<uint32_t>(kPlaybackLowBits + 4 * i, load<uint8_t>(entry) & 0x1F);
    }

    // Each team byte selects a word of the team record's table at +4.
    uint32_t value = 0;
    for (uint32_t team = 0; team < 2; ++team) {
        const int32_t index = load<int8_t>(record + kTeamBytes + team);
        value = load<uint32_t>(team_at(context, team) + 4 + 4 * static_cast<uint32_t>(index));
        store<uint8_t>(kPlaybackTeam + team, static_cast<uint8_t>(value));
    }
    return value;
}

// replay_restore_ball: puts the ball back at the replay's start: the position
// saved at 0C29DD28 goes to the world's event ring (a new track when
// `new_track` is nonzero, else the current entry), the kind word is set to
// all nets (120), and the frame's two recorded slots are written back
// crosswise, as the game does: the +8 record's slot (0C29DD34) to the world's
// owner word +0x38A8 and the world's owner (0C29DD38) to the +8 record's +0x50.
void replay_restore_ball(ContextPointer context, uint32_t new_track) {
    constexpr uint32_t kBeginTrack = 0x0C070E30;        // match_begin_event_track(world, x, y, z)
    constexpr uint32_t kSetPosition = 0x0C071FE2;       // match_event_set_position(world, x, y, z)
    constexpr uint32_t kSavedPosition = 0x0C29DD28;     // three floats
    constexpr uint32_t kFrameRecord8Slot = 0x0C29DD34, kFrameWorldOwner = 0x0C29DD38;
    constexpr uint32_t kKindWord = 0x3B20, kWorldOwnerWord = 0x38A8, kRecord8SlotWord = 0x50;
    constexpr int16_t kAllNetKinds = 120;
    const float y = load<float>(kSavedPosition + 4);
    const float z = load<float>(kSavedPosition + 8);
    const float x = load<float>(kSavedPosition);
    {
        // Saved pr.
        GuestFrame frame(4);
        const uint32_t world = load<uint32_t>(context.address + 4);
        call_game(new_track != 0 ? kBeginTrack : kSetPosition, world, x, y, z);
    }
    store<int16_t>(load<uint32_t>(context.address + 4) + kKindWord, kAllNetKinds);
    store<uint32_t>(load<uint32_t>(context.address + 4) + kWorldOwnerWord, load<uint32_t>(kFrameRecord8Slot));
    store<uint32_t>(load<uint32_t>(context.address + 8) + kRecord8SlotWord, load<uint32_t>(kFrameWorldOwner));
}

namespace {

// Kinds 1 to 3: the ball, the players' actions and the players' positions.
//
// Their fields are packed with the Katana bitfield helpers; a field is named
// by its distance from the top of its word and its width (`field` below), so
// field(10, 13) is bits 9..21.
//
// Kind 1 (12 bytes, one record per pair of frames): the even frame in full,
// the odd frame as differences from it. Distances are 1/400.
//
//     word  field     frame  content
//     +0    (0, 5)    even   low byte of the slot word +0x50 of the context's +8 record, plus 5
//     +0    (5, 5)    odd    the same
//     +0    (10, 13)  even   ball height, 0..8191
//     +0    (23, 9)   odd    height difference, -255..255
//     +4    (0, 15)   even   ball z, -16383..16383
//     +4    (15, 16)  even   ball x, -32767..32767
//     +8    (0, 9)    odd    z difference
//     +8    (9, 9)    odd    x difference
//     +8    (18, 5)   even   the world's owner byte (+0x38A8), plus 5
//     +8    (23, 5)   odd    the same
//     +8    (28, 1)   even   1 while the world's word +0x38B8 is zero
//     +8    (29, 1)   odd    the same
//
// Kind 2 (one record per four frames, rewritten on each of them): a word per
// player (+4 * i), a byte per player at +88 + i, and three bytes at +110.
//
//     (0, 1)    set when the player is written while its flags bit 12 is set
//               or the match state's word +0x24 is zero; cleared on the
//               record's first frame
//     (1, 2)    the frame within the record (frame & 3)
//     (3, 10)   action index (player +0x44)
//     (13, 10)  action time (player +0x4A0) * 2, 0..1023
//     (23, 5)   action rate (player +0x4A8) * 15, 0..31
//     (28, 1)   flags bit 1
//     (29, 1)   bit 5 of byte +25 of the player's action record
//     (30, 1)   flags bit 2
//     (31, 1)   flags bit 3
//     +88 + i   the player's word +0x2C >> 8
//     +110      the ring's time since the previous entry >> 8 (first frame only)
//     +111/112  the current ring entry's halfwords +2 / +4 >> 8 (first frame only)
//
// Kind 3 (one record per eight frames): a word per player with its position
// (1/100; height 1/200), written on the record's first frame, and a word at
// +88 written every frame while one of two sources is active.
//
//     (0, 14)   x, -8191..8191
//     (14, 5)   height, -15..15
//     (19, 13)  z, -4095..4095
//     +88 (0, 3)    the frame within the record (frame & 7)
//     +88 (3, 2)    source: 1 = the context's +0x14 record, 2 = its +0x10 record
//     +88 (5, 5)    a slot of the source, plus 5
//     +88 (10, 5)   a second slot (first source only), plus 5
//
// Slots are stored biased by 5 so that -1 ("none") survives the unsigned field
// and are unbiased again on playback. Which game objects the context's +8,
// +0x10 and +0x14 records are is not established.

constexpr uint32_t field(uint32_t fromTop, uint32_t width) { return fromTop << 8 | width; }

constexpr uint32_t kKindBall = 1, kKindActions = 2, kKindPositions = 3;
constexpr uint32_t kContextWorld = 0x04;          // the world record (the event ring and match-wide state)
constexpr uint32_t kContextRecord8 = 0x08;        // record with a player slot word at +0x50
constexpr uint32_t kContextSourceB = 0x10;        // kind-3 source 2: slot word at +0x14, gate word at +0x08
constexpr uint32_t kContextSourceA = 0x14;        // kind-3 source 1: gate word at +164, slot bytes at +126/+127
constexpr uint32_t kContextState = 0x34;          // the match state: word +0x24 tested by kind 2
constexpr uint32_t kContextActions = 0x38;        // table of action record pointers, by action index
constexpr uint32_t kWorldCurrentEntry = 0x3898;   // pointer to the event ring's current entry (the ball's sample)
constexpr uint32_t kWorldOwner = 0x38A8;          // owner slot (its low byte is recorded)
constexpr uint32_t kWorldWord38B8 = 0x38B8;
constexpr uint32_t kRecord8Slot = 0x50;
constexpr uint32_t kStateWord24 = 0x24;
constexpr int32_t kSlotBias = 5;

// Kind-1 fields.
constexpr uint32_t kRecord8SlotEven = field(0, 5), kRecord8SlotOdd = field(5, 5);
constexpr uint32_t kBallHeight = field(10, 13), kBallHeightDelta = field(23, 9);
constexpr uint32_t kBallZ = field(0, 15), kBallX = field(15, 16);
constexpr uint32_t kBallZDelta = field(0, 9), kBallXDelta = field(9, 9);
constexpr uint32_t kWorldOwnerEven = field(18, 5), kWorldOwnerOdd = field(23, 5);
constexpr uint32_t kBallFlagEven = field(28, 1), kBallFlagOdd = field(29, 1);
constexpr float kBallScale = 400.0f;

// Kind-2 fields.
constexpr uint32_t kActionSubFrame = field(1, 2), kActionIndexField = field(3, 10);
constexpr uint32_t kActionTimeField = field(13, 10), kActionRateField = field(23, 5);
constexpr uint32_t kActionFlag1 = field(28, 1), kActionFlag2 = field(30, 1), kActionFlag3 = field(31, 1);
constexpr uint32_t kActionMarkByte = 3;           // byte of the word holding field (0, 1) as its bit 7
constexpr uint32_t kActionBytes = 88, kActionRingBytes = 110;

// Kind-3 fields.
constexpr uint32_t kPositionX = field(0, 14), kPositionHeight = field(14, 5), kPositionZ = field(19, 13);
constexpr uint32_t kSourceWord = 88;
constexpr uint32_t kSourceSubFrame = field(0, 3), kSourceKind = field(3, 2);
constexpr uint32_t kSourceSlot = field(5, 5), kSourceSlot2 = field(10, 5);

// Ball frame read back for playback.
constexpr uint32_t kFrameBallPosition = 0x0C29DD28;   // three floats: x, height, z
constexpr uint32_t kFrameRecord8Slot = 0x0C29DD34;   // the +8 record's slot (kind-1 (0|5, 5)) unbiased, 0..21
constexpr uint32_t kFrameWorldOwner = 0x0C29DD38;    // the world's owner (kind-1 (18|23, 5)) unbiased, 0..21
constexpr uint32_t kFrameOwnerValid = 0x0C29DD3C;     // kind-1 flag: 1 while the world word +0x38B8 was zero
// Player positions read back for playback (one float per player each).
constexpr uint32_t kFramePlayerX = 0x0C29DF48, kFramePlayerHeight = 0x0C29DFA0, kFramePlayerZ = 0x0C29DFF8;
constexpr uint32_t kFrameSourceKind = 0x0C29E050;     // s8: kind-3 source, 0 when the record is from another frame
constexpr uint32_t kFrameSourceSlot = 0x0C29E051;     // s8
constexpr uint32_t kFrameSourceSlot2 = 0x0C29E052;    // s8

// The action record of `player`'s current action: two loads, the table's
// address in the context and then its entry.
uint32_t action_record(ContextPointer context, const ReplayPlayer& player) {
    const uint32_t table = load<uint32_t>(context.address + kContextActions);
    return load<uint32_t>(table + 4 * static_cast<uint32_t>(static_cast<int32_t>(player.action())));
}

// Integer clamp as the original tests it: below the low bound first.
int32_t limit(int32_t value, int32_t low, int32_t high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

// Float clamp of the kind-2 values, tested in the original's order; a NaN
// fails both tests and goes through unchanged.
float limit_float(float value, float high) {
    if (0.0f > value) return 0.0f;
    if (value > high) return high;
    return value;
}

// The compiler's float-to-unsigned conversion: values above 2^31 are brought
// into the signed range first.
uint32_t float_to_unsigned(float value) { return op_ftrc(value > 0x1p31f ? value + -0x1p32f : value); }

// The compiler's unsigned-to-float conversion: converted as signed, then 2^32
// added when the top bit is set.
float unsigned_to_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result = result + 0x1p32f;
    return result;
}

float signed_field(uint32_t address, uint32_t packed, float scale) {
    return static_cast<float>(bitfield_extract_s32(address, packed)) / scale;
}

// A signed slot byte plus the slot bias. Kind 1 keeps it in a byte first, so
// it reaches the field as an unsigned 8-bit value; kind 3 passes the sum on.
uint32_t biased_slot_byte(uint32_t address) { return static_cast<uint8_t>(load<int8_t>(address) + kSlotBias); }
uint32_t biased_slot(uint32_t address) { return static_cast<uint32_t>(load<int8_t>(address) + kSlotBias); }

// A difference to the even frame's field, clamped to the 9-bit range.
int32_t delta(uint32_t value, uint32_t keyValue) { return limit(static_cast<int32_t>(value - keyValue), -255, 255); }

}  // namespace

// replay_write_kind1_record: records the ball for `frame`: on even frames its
// position and the two slots in full, on odd frames the differences.
void replay_write_kind1_record(ContextPointer context, int32_t frame) {
    // Saved r11..r13, pr and three locals (the frame first).
    GuestFrame stack(28);
    store<int32_t>(stack[0], frame);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindBall, frame);
    const bool evenFrame = (static_cast<uint32_t>(frame) & 1) == 0;

    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const uint32_t owner = biased_slot_byte(world + kWorldOwner);
    const uint32_t slot = biased_slot_byte(load<uint32_t>(context.address + kContextRecord8) + kRecord8Slot);
    const uint32_t flag = load<uint32_t>(world + kWorldWord38B8) == 0 ? 1 : 0;
    const uint32_t ball = load<uint32_t>(world + kWorldCurrentEntry);
    const uint32_t x = op_ftrc(load<float>(ball + 0x08) * kBallScale);
    const uint32_t height = op_ftrc(load<float>(ball + 0x0C) * kBallScale);
    const uint32_t z = op_ftrc(load<float>(ball + 0x10) * kBallScale);

    if (evenFrame) {
        bitfield_store_u32(record, kRecord8SlotEven, slot);
        bitfield_store_u32(record + 8, kWorldOwnerEven, owner);
        bitfield_store_u32(record + 8, kBallFlagEven, flag);
        bitfield_store_s32(record + 4, kBallX, limit(static_cast<int32_t>(x), -32767, 32767));
        bitfield_store_u32(record, kBallHeight, limit(static_cast<int32_t>(height), 0, 8191));
        bitfield_store_s32(record + 4, kBallZ, limit(static_cast<int32_t>(z), -16383, 16383));
        return;
    }
    bitfield_store_u32(record, kRecord8SlotOdd, slot);
    bitfield_store_u32(record + 8, kWorldOwnerOdd, owner);
    bitfield_store_u32(record + 8, kBallFlagOdd, flag);
    // The differences are taken from the stored (clamped) even-frame values.
    bitfield_store_s32(record + 8, kBallXDelta,
                       delta(x, static_cast<uint32_t>(bitfield_extract_s32(record + 4, kBallX))));
    bitfield_store_s32(record, kBallHeightDelta, delta(height, bitfield_extract_u32(record, kBallHeight)));
    bitfield_store_s32(record + 8, kBallZDelta,
                       delta(z, static_cast<uint32_t>(bitfield_extract_s32(record + 4, kBallZ))));
}

// replay_read_kind1_record: the ball of `frame` plus `fraction`/256 of a
// frame for playback: its position (interpolated towards the next record's
// even frame on odd frames) and the two slots and the flag of the frame.
void replay_read_kind1_record(int32_t frame, int32_t fraction) {
    constexpr float kFractionScale = 256.0f;
    constexpr int32_t kLastSlot = 21;
    // Saved r12, r13, fr15, pr and a word holding `fraction`.
    GuestFrame stack(20);
    store<int32_t>(stack[0], fraction);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindBall, frame);
    const uint32_t next = call_game<uint32_t>(kReplayRecordAddress, kKindBall, frame + 2);
    const bool evenFrame = (static_cast<uint32_t>(frame) & 1) == 0;

    const float t = static_cast<float>(fraction) / kFractionScale;
    const float keyX = signed_field(record + 4, kBallX, kBallScale);
    const float keyHeight = unsigned_to_float(bitfield_extract_u32(record, kBallHeight)) / kBallScale;
    const float keyZ = signed_field(record + 4, kBallZ, kBallScale);
    const float deltaX = signed_field(record + 8, kBallXDelta, kBallScale);
    const float deltaHeight = signed_field(record, kBallHeightDelta, kBallScale);
    const float deltaZ = signed_field(record + 8, kBallZDelta, kBallScale);
    const float nextX = signed_field(next + 4, kBallX, kBallScale);
    const float nextHeight = unsigned_to_float(bitfield_extract_u32(next, kBallHeight)) / kBallScale;
    const float nextZ = signed_field(next + 4, kBallZ, kBallScale);

    float x, height, z;
    if (evenFrame) {
        // Towards the odd frame.
        store<uint32_t>(kFrameRecord8Slot, bitfield_extract_u32(record, kRecord8SlotEven));
        store<uint32_t>(kFrameWorldOwner, bitfield_extract_u32(record + 8, kWorldOwnerEven));
        store<uint32_t>(kFrameOwnerValid, (load<int8_t>(record + 8) & 0x08) != 0 ? 1 : 0);
        x = t * deltaX + keyX;
        height = t * deltaHeight + keyHeight;
        z = t * deltaZ + keyZ;
    } else {
        // From the odd frame towards the next record's even frame.
        store<uint32_t>(kFrameRecord8Slot, bitfield_extract_u32(record, kRecord8SlotOdd));
        store<uint32_t>(kFrameWorldOwner, bitfield_extract_u32(record + 8, kWorldOwnerOdd));
        store<uint32_t>(kFrameOwnerValid, (load<int8_t>(record + 8) & 0x04) != 0 ? 1 : 0);
        x = keyX + (t * ((nextX - keyX) - deltaX) + deltaX);
        height = keyHeight + (t * ((nextHeight - keyHeight) - deltaHeight) + deltaHeight);
        z = keyZ + (t * ((nextZ - keyZ) - deltaZ) + deltaZ);
    }

    // Unbias the slots; anything outside 0..21 becomes 0. Each test re-reads
    // the global, as the original does.
    store<int32_t>(kFrameRecord8Slot, load<int32_t>(kFrameRecord8Slot) - kSlotBias);
    store<int32_t>(kFrameWorldOwner, load<int32_t>(kFrameWorldOwner) - kSlotBias);
    if (load<int32_t>(kFrameRecord8Slot) < 0) store<int32_t>(kFrameRecord8Slot, 0);
    if (load<int32_t>(kFrameWorldOwner) < 0) store<int32_t>(kFrameWorldOwner, 0);
    if (load<int32_t>(kFrameRecord8Slot) > kLastSlot) store<int32_t>(kFrameRecord8Slot, 0);
    if (load<int32_t>(kFrameWorldOwner) > kLastSlot) store<int32_t>(kFrameWorldOwner, 0);
    store<float>(kFrameBallPosition, x);
    store<float>(kFrameBallPosition + 4, height);
    store<float>(kFrameBallPosition + 8, z);
}

// replay_write_kind2_record: records the players' actions for `frame`. On the
// record's first frame every present player is written, with the ring bytes;
// on the other three only players whose flags bit 12 is set, or every one
// while the match state's word +0x24 is zero.
void replay_write_kind2_record(ContextPointer context, int32_t frame) {
    constexpr float kTimeSteps = 2.0f, kTimeLimit = 1023.0f;
    constexpr float kRateSteps = 15.0f, kRateLimit = 31.0f;
    constexpr uint32_t kTimeDelta = 0x0C072012;    // match_event_time_delta(world)
    constexpr uint32_t kActionBit5 = 0x04;         // byte 0 of the word: field (29, 1)
    constexpr uint32_t kActionRecordFlags = 25;    // byte of the action record
    constexpr uint32_t kFlagsWrittenAlways = 1u << 12;
    const uint32_t subFrame = static_cast<uint32_t>(frame) & 3;
    const bool firstFrame = subFrame == 0;

    // Saved r8..r13, pr and two locals: the frame, then the frame within the record.
    GuestFrame stack(36);
    store<int32_t>(stack[0], frame);
    store<uint32_t>(stack[4], subFrame);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindActions, frame);
    const auto matchStateZero = [&] {
        return load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateWord24) == 0;
    };

    if (firstFrame) {
        const int32_t timeDelta = call_game<int32_t>(kTimeDelta, load<uint32_t>(context.address + kContextWorld));
        store<int8_t>(record + kActionRingBytes, static_cast<int8_t>(static_cast<int16_t>(timeDelta) >> 8));
        const auto entryHigh = [&](uint32_t offset) {
            const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldCurrentEntry);
            return static_cast<int8_t>(load<int16_t>(entry + offset) >> 8);
        };
        store<int8_t>(record + kActionRingBytes + 1, entryHigh(2));
        store<int8_t>(record + kActionRingBytes + 2, entryHigh(4));
    }

    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const ReplayPlayer player(player_at(context, i));
        if (player.presence() == 0) continue;
        if (!firstFrame && (player.flags() & kFlagsWrittenAlways) == 0 && !matchStateZero()) continue;

        const uint32_t word = record + 4 * i;
        bitfield_store_u32(word, kActionSubFrame, subFrame);
        bitfield_store_u32(word, kActionIndexField, static_cast<uint32_t>(static_cast<int32_t>(player.action())));
        // The original also holds a second, differently ordered clamp of these
        // two values, guarded by a register it sets to 1 on entry and never
        // changes; only this arm can run.
        bitfield_store_u32(word, kActionTimeField,
                           float_to_unsigned(limit_float(player.action_time() * kTimeSteps, kTimeLimit)));
        bitfield_store_u32(word, kActionRateField,
                           float_to_unsigned(limit_float(player.action_rate() * kRateSteps, kRateLimit)));
        bitfield_store_u32(word, kActionFlag1, (player.flags() >> 1) & 1);
        const bool actionBit5 = (load<int8_t>(action_record(context, player) + kActionRecordFlags) & 0x20) != 0;
        const uint8_t low = static_cast<uint8_t>(load<int8_t>(word));
        store<uint8_t>(word, static_cast<uint8_t>(actionBit5 ? (low | kActionBit5) : (low & ~kActionBit5)));
        bitfield_store_u32(word, kActionFlag2, (player.flags() >> 2) & 1);
        bitfield_store_u32(word, kActionFlag3, (player.flags() >> 3) & 1);
        store<int8_t>(record + kActionBytes + i, static_cast<int8_t>(player.word_2c() >> 8));

        const uint32_t mark = word + kActionMarkByte;
        if (firstFrame) store<uint8_t>(mark, static_cast<uint8_t>(load<int8_t>(mark) & 0x7F));
        if ((player.flags() & kFlagsWrittenAlways) != 0 || matchStateZero()) {
            store<uint8_t>(mark, static_cast<uint8_t>(load<int8_t>(mark) | 0x80));
        }
    }
}

// replay_write_kind3_record: on the record's first frame, the positions of
// all present players; then, on every frame while one of the two sources is
// active, the source word at +88.
void replay_write_kind3_record(ContextPointer context, int32_t frame) {
    constexpr float kPlanarSteps = 100.0f, kHeightSteps = 200.0f;
    constexpr uint32_t kSourceAGate = 164, kSourceASlot = 126, kSourceASlot2 = 127;
    constexpr uint32_t kSourceBGate = 0x08, kSourceBSlot = 0x14;
    constexpr uint32_t kSourceByte = kSourceWord + 2, kSourceByte2 = kSourceWord + 3;
    const uint32_t subFrame = static_cast<uint32_t>(frame) & 7;
    const bool firstFrame = subFrame == 0;

    // Saved r12, r13, pr and three locals: the frame, the frame within the
    // record and whether it is the first.
    GuestFrame stack(24);
    store<int32_t>(stack[0], frame);
    store<uint32_t>(stack[4], subFrame);
    store<uint32_t>(stack[8], firstFrame ? 1 : 0);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindPositions, frame);

    if (firstFrame) {
        for (uint32_t i = 0; i < kPlayerCount; ++i) {
            const ReplayPlayer player(player_at(context, i));
            if (player.presence() == 0) continue;
            const uint32_t word = record + 4 * i;
            // As in kind 2, the original's alternative clamp order sits behind a
            // register set to 1 on entry; only this one can run.
            bitfield_store_s32(word, kPositionX,
                               limit(static_cast<int32_t>(op_ftrc(player.x() * kPlanarSteps)), -8191, 8191));
            bitfield_store_s32(word, kPositionHeight,
                               limit(static_cast<int32_t>(op_ftrc(player.height() * kHeightSteps)), -15, 15));
            bitfield_store_s32(word, kPositionZ,
                               limit(static_cast<int32_t>(op_ftrc(player.z() * kPlanarSteps)), -4095, 4095));
        }
        // Clear the source fields: (10, 5) and (5, 5) through the byte and the
        // halfword at +90, (3, 2) and (0, 3) through the byte at +91.
        store<uint8_t>(record + kSourceByte, static_cast<uint8_t>(load<int8_t>(record + kSourceByte) & 0xC1));
        store<uint16_t>(record + kSourceByte, static_cast<uint16_t>(load<int16_t>(record + kSourceByte) & 0xF83F));
        store<uint8_t>(record + kSourceByte2, static_cast<uint8_t>(load<int8_t>(record + kSourceByte2) & 0xE7));
        store<uint8_t>(record + kSourceByte2, static_cast<uint8_t>(load<int8_t>(record + kSourceByte2) & 0x1F));
    }

    const auto sourceA = [&] { return load<uint32_t>(context.address + kContextSourceA); };
    const auto sourceB = [&] { return load<uint32_t>(context.address + kContextSourceB); };
    if (load<uint32_t>(sourceA() + kSourceAGate) == 0 && load<uint32_t>(sourceB() + kSourceBGate) == 0) return;

    const uint32_t word = record + kSourceWord;
    bitfield_store_u32(word, kSourceSubFrame, subFrame);
    const auto setKind = [&](uint8_t kind) {
        store<uint8_t>(record + kSourceByte2,
                       static_cast<uint8_t>((load<int8_t>(record + kSourceByte2) & 0xE7) | kind));
    };
    if (load<uint32_t>(sourceA() + kSourceAGate) != 0) {
        setKind(0x08);    // source 1
        bitfield_store_u32(word, kSourceSlot, biased_slot(sourceA() + kSourceASlot));
        bitfield_store_u32(word, kSourceSlot2, biased_slot(sourceA() + kSourceASlot2));
    } else {
        setKind(0x10);    // source 2
        bitfield_store_u32(word, kSourceSlot, load<uint32_t>(sourceB() + kSourceBSlot) + kSlotBias);
        // The second slot becomes 3 (-2 once unbiased).
        store<uint8_t>(record + kSourceByte, static_cast<uint8_t>((load<int8_t>(record + kSourceByte) & 0xC1) | 0x06));
    }
}

// replay_read_kind3_record: the players' positions at `frame` plus
// `fraction`/256 of a frame, interpolated between this record and the next
// one (eight frames on); the height comes from the action rather than the
// record. Then the source fields, when the record's word at +88 was written
// on this very frame.
void replay_read_kind3_record(ContextPointer context, int32_t frame, int32_t fraction) {
    constexpr uint32_t kKindHeightDifference = 0x0C068AFC;   // ai_kind_height_difference(kind entry, player)
    constexpr uint32_t kKindEntry = 628;
    constexpr float kFractionScale = 256.0f, kFramesPerRecord = 8.0f, kPlanarSteps = 100.0f;
    constexpr uint32_t kActionRecordFlags = 25;
    constexpr uint32_t kRiseStart = 152, kPeak = 116, kFallEnd = 156;    // action record floats (action times)

    // Saved r8..r13, fr12..fr15, pr and seven locals.
    GuestFrame stack(72);
    store<int32_t>(stack[24], fraction);
    const uint32_t record = call_game<uint32_t>(kReplayRecordAddress, kKindPositions, frame);
    const uint32_t next = call_game<uint32_t>(kReplayRecordAddress, kKindPositions, frame + 8);
    store<uint32_t>(stack[16], next);
    const uint32_t subFrame = static_cast<uint32_t>(frame) & 7;
    store<uint32_t>(stack[20], subFrame);
    const float t =
        (static_cast<float>(static_cast<int32_t>(subFrame)) + static_cast<float>(fraction) / kFractionScale) /
        kFramesPerRecord;
    store<float>(stack[0], t);

    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const ReplayPlayer player(player_at(context, i));
        if (player.presence() == 0) continue;
        const float x0 = signed_field(record + 4 * i, kPositionX, kPlanarSteps);
        store<float>(stack[4], x0);
        const float z0 = signed_field(record + 4 * i, kPositionZ, kPlanarSteps);
        const float x1 = signed_field(next + 4 * i, kPositionX, kPlanarSteps);
        store<float>(stack[8], x1);
        const float z1 = signed_field(next + 4 * i, kPositionZ, kPlanarSteps);
        store<float>(stack[12], z1);

        const uint32_t action = action_record(context, player);
        const float lift = call_game<float>(kKindHeightDifference, player.linked() + kKindEntry, player.address());
        // The height rises linearly from the action's start time to its peak
        // and falls back to zero at its end; outside that range it is zero.
        float height = 0.0f;
        if ((load<int8_t>(action + kActionRecordFlags) & 1) == 1) {
            const float time = player.action_time();
            if (!(load<float>(action + kRiseStart) > time) && !(time > load<float>(action + kPeak))) {
                height = (lift * (time - load<float>(action + kRiseStart))) /
                         (load<float>(action + kPeak) - load<float>(action + kRiseStart));
            } else if (time > load<float>(action + kPeak) && !(time > load<float>(action + kFallEnd))) {
                height = (lift * (load<float>(action + kFallEnd) - time)) /
                         (load<float>(action + kFallEnd) - load<float>(action + kPeak));
            }
        }
        store<float>(kFramePlayerX + 4 * i, t * (x1 - x0) + x0);
        store<float>(kFramePlayerHeight + 4 * i, height);
        store<float>(kFramePlayerZ + 4 * i, t * (z1 - z0) + z0);
    }

    if (bitfield_extract_u32(record + kSourceWord, kSourceSubFrame) == subFrame) {
        store<uint8_t>(kFrameSourceKind, static_cast<uint8_t>(bitfield_extract_u32(record + kSourceWord, kSourceKind)));
        store<uint8_t>(kFrameSourceSlot,
                       static_cast<uint8_t>(bitfield_extract_u32(record + kSourceWord, kSourceSlot) - kSlotBias));
        store<uint8_t>(kFrameSourceSlot2,
                       static_cast<uint8_t>(bitfield_extract_u32(record + kSourceWord, kSourceSlot2) - kSlotBias));
    } else {
        store<uint8_t>(kFrameSourceSlot2, 0);
        store<uint8_t>(kFrameSourceSlot, 0);
        store<uint8_t>(kFrameSourceKind, 0);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D0BE0, replay_restore_ball, game::match::replay_restore_ball)
VS2_GAME_FUNCTION(0x0C0D18EC, replay_write_kind4_record, game::match::replay_write_kind4_record)
VS2_GAME_FUNCTION(0x0C0D19EC, replay_read_kind4_record, game::match::replay_read_kind4_record)
VS2_GAME_FUNCTION(0x0C0D07FC, replay_write_kind1_record, game::match::replay_write_kind1_record)
VS2_GAME_FUNCTION(0x0C0D09F8, replay_read_kind1_record, game::match::replay_read_kind1_record)
VS2_GAME_FUNCTION(0x0C0D0C4C, replay_write_kind2_record, game::match::replay_write_kind2_record)
VS2_GAME_FUNCTION(0x0C0D13A0, replay_write_kind3_record, game::match::replay_write_kind3_record)
VS2_GAME_FUNCTION(0x0C0D1696, replay_read_kind3_record, game::match::replay_read_kind3_record)
