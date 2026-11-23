// Per-frame work on the 22 player records and the two team records of the
// match controller: nearest-player searches, flag resets and the ball-zone
// update. The controller is reached through the "current object" register
// (see match_record.h).
//
// Player records are found through the controller's pointer table (+0xC4);
// a second record hangs off each at +0xD00 (its byte at +15 is 1 for a player
// that is skipped by the nearest-player searches). A player's position is
// the floats at +0x470 (x) and +0x478 (z).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPlayerExtra = 0xD00;
constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
constexpr float kFarthest = 1000000.0f;    // initial "best" squared distance

// Shared body of the nearest-member searches. The team record gives the range
// of player indices: from its word at +4 plus `offset` (a signed byte) to its
// word at +0x2C, inclusive. Players whose flag byte is 1 and the indices
// accepted by `excluded` are skipped; the nearest of the rest to (x, z) wins.
// With no candidate the team's word at +0x2C comes back.
template <typename Excluded>
int32_t nearest_member(ContextPointer context, uint32_t team, uint32_t offset, float x, float z, Excluded excluded) {
    constexpr uint32_t kFirst = 4, kLast = 0x2C;
    constexpr int32_t kNone = -2;
    const MatchContext controller(context);
    const uint32_t record = controller.team(team);
    const int32_t last = load<int32_t>(record + kLast);
    float best = kFarthest;
    int32_t found = kNone;
    for (int32_t i = static_cast<int32_t>(static_cast<int8_t>(offset)) + load<int32_t>(record + kFirst); i <= last;
         ++i) {
        const uint32_t player = controller.player(static_cast<uint32_t>(i));
        if (load<int8_t>(load<uint32_t>(player + kPlayerExtra) + 15) == 1) continue;
        if (excluded(i)) continue;
        const float dx = x - load<float>(player + kPlayerX);
        const float dz = z - load<float>(player + kPlayerZ);
        const float distance = dx * dx + dz * dz;    // fmac: dz*dz first, then dx*dx added
        if (best > distance) {
            best = distance;
            found = i;
        }
    }
    return found == kNone ? load<int32_t>(record + kLast) : found;
}

}  // namespace

// team_find_nearest_member: the nearest member of `team` to (x, z), skipping flagged players.
int32_t team_find_nearest_member(ContextPointer context, uint32_t team, uint32_t offset, float x, float z) {
    return nearest_member(context, team, offset, x, z, [](int32_t) { return false; });
}

// team_find_nearest_excl1: the same, also skipping player `first`.
int32_t team_find_nearest_excl1(ContextPointer context, uint32_t team, uint32_t first, uint32_t offset, float x,
                                float z) {
    return nearest_member(context, team, offset, x, z,
                          [first](int32_t i) { return first == static_cast<uint32_t>(i); });
}

// team_find_nearest_excl2: the same, also skipping players `first` and `second`.
int32_t team_find_nearest_excl2(ContextPointer context, uint32_t team, uint32_t first, uint32_t second, uint32_t offset,
                                float x, float z) {
    return nearest_member(context, team, offset, x, z, [first, second](int32_t i) {
        return first == static_cast<uint32_t>(i) || second == static_cast<uint32_t>(i);
    });
}

// team_clear_round_flags: for the players from the range record's word at +4 up to its
// word at +0x2C (inclusive, the end re-read every time), clears the byte at
// +0x23D and the word at +0x3E0 of their second record.
void team_clear_round_flags(ContextPointer context, uint32_t range) {
    constexpr uint32_t kFirst = 4, kLast = 0x2C;
    constexpr uint32_t kFlagByte = 0x23D, kFlagWord = 0x3E0;
    const MatchContext controller(context);
    for (int32_t i = load<int32_t>(range + kFirst); i <= load<int32_t>(range + kLast); ++i) {
        const uint32_t extra = load<uint32_t>(controller.player(static_cast<uint32_t>(i)) + kPlayerExtra);
        store<uint8_t>(extra + kFlagByte, 0);
        store<uint32_t>(extra + kFlagWord, 0);
    }
}

// match_ball_state_sync: per-frame synchronisation of a ball-state record. Copies the
// byte at +0xC0 to +0xC1; drops the word at +0x328 (when it is 1) if the
// structure behind the controller's +8 says so; then, while the word at +0x78
// is zero, counts frames in the word at +0x3B4 as long as a bit of the
// controller's mask (+0x3C) is set in the table entry (44 bytes, at
// 0C192ED4) of the record's owner, found through the controller's table at
// +0x5C by the record's first byte.
void ball_state_sync(ContextPointer context, uint32_t record) {
    constexpr uint32_t kByteSrc = 0xC0, kByteDst = 0xC1;
    constexpr uint32_t kActiveWord = 0x328, kFlagsWord = 0x2E4, kIdleWord = 0x78, kCounter = 0x3B4;
    constexpr uint32_t kStructureLimit = 184, kStructureA = 28, kStructureB = 32;
    constexpr int32_t kLimit = 210;
    constexpr uint32_t kBlockingFlags = 0x82;
    constexpr uint32_t kMaskTable = 0x0C192ED4, kMaskEntrySize = 44;
    constexpr uint32_t kOwnerTable = 0x5C, kMask = 0x3C;    // controller: pointers to owner records, mask word

    store<uint8_t>(record + kByteDst, static_cast<uint8_t>(load<int8_t>(record + kByteSrc)));
    if (load<uint32_t>(record + kActiveWord) == 1) {
        const uint32_t structure = load<uint32_t>(context.address + 8);
        if (load<uint32_t>(structure + kStructureLimit) != 0) {
            if (load<int32_t>(structure + kStructureLimit) > kLimit ||
                load<uint32_t>(structure + kStructureA) != load<uint32_t>(structure + kStructureB) ||
                (load<uint32_t>(record + kFlagsWord) & kBlockingFlags) != 0) {
                store<uint32_t>(record + kActiveWord, 0);
            }
        }
    }
    if (load<uint32_t>(record + kIdleWord) == 0) {
        const uint32_t ownerIndex = static_cast<uint32_t>(load<int8_t>(record));
        const uint32_t owner = load<uint32_t>(context.address + kOwnerTable + 4 * ownerIndex);
        const uint32_t entry = load<uint32_t>(owner) * kMaskEntrySize;
        if ((load<uint32_t>(kMaskTable + entry) & load<uint32_t>(context.address + kMask)) != 0) {
            store<uint32_t>(record + kCounter, load<uint32_t>(record + kCounter) + 1);
        } else {
            store<uint32_t>(record + kCounter, 0);
        }
    }
}

// map_cell_flags_at: a byte of the map table at 0C1945D4, chosen by the team
// record's flag byte (+0x30) and by `position` (a 16-bit value, offset by 4096
// and divided by 8192: the coarse cell, two bytes per cell).
int32_t map_cell_flags_at(ContextPointer context, uint32_t team, uint32_t position) {
    constexpr uint32_t kMap = 0x0C1945D4;
    constexpr uint32_t kTeamFlag = 0x30;
    constexpr uint32_t kBias = 4096;
    constexpr int kCellShift = 13;
    const uint32_t record = MatchContext(context).team(static_cast<uint32_t>(static_cast<int8_t>(team)));
    const int32_t flag = load<int8_t>(record + kTeamFlag);
    const int32_t cell = static_cast<int32_t>(kBias + (position & 0xFFFF)) >> kCellShift;
    return load<int8_t>(kMap + 2 * static_cast<uint32_t>(cell) + static_cast<uint32_t>(flag));
}

// match_position_outside_window: 1 when the float at +8 of the object behind +0x3898 of
// `world` is outside the window of +-33.37: beyond the upper limit for a team
// whose flag byte (+0x30) is zero, below the lower limit otherwise.
int32_t position_outside_window(ContextPointer context, uint32_t world, uint32_t team) {
    constexpr uint32_t kObjectPointer = 14488, kObjectCoordinate = 8, kTeamFlag = 0x30;
    constexpr float kLimit = 33.37f;
    const uint32_t record = MatchContext(context).team(team & 0xFF);
    const float coordinate = load<float>(load<uint32_t>(world + kObjectPointer) + kObjectCoordinate);
    if (load<int8_t>(record + kTeamFlag) == 0) return !(kLimit > coordinate);
    return !(coordinate > -kLimit);
}

// match_add_score_part: adds a scaled value to the 16-bit score accumulator at
// 0C2E2098: the team record's signed byte at +0x3BC times 1000, times the
// float at +0x48 truncated, each product taken as 16-bit values by the
// original's multiplies.
void add_score_part(ContextPointer context, uint32_t team) {
    constexpr uint32_t kAccumulator = 0x0C2E2098;
    constexpr uint32_t kSignedByte = 0x3BC, kFloat = 0x48;
    constexpr int32_t kScale = 1000;
    const uint32_t record = MatchContext(context).team(team & 0xFF);
    const int32_t sum = load<int16_t>(kAccumulator);
    const int32_t scaled = static_cast<int32_t>(load<int8_t>(record + kSignedByte)) * kScale;
    const int32_t amount = static_cast<int32_t>(op_ftrc(load<float>(record + kFloat)));
    const int32_t product =
        static_cast<int32_t>(static_cast<int16_t>(amount)) * static_cast<int32_t>(static_cast<int16_t>(scaled));
    store<uint16_t>(kAccumulator, static_cast<uint16_t>(sum + product));
}

// match_add_score_situation (0C0944D0): adds to the same accumulator a weight for the state of the score and
// the match clock (the match state's word +0x30, read again before each test), times one of the team's
// floats truncated (16-bit products again). With the scores of `team`'s side and of its opponent (the team
// record's byte +1) within one goal the float is +0x4C and the weight 1500 above 1800 frames, 3000 above 900,
// 4500 above 0 and 15000 at 0; otherwise the float is +0x48 when the side leads (+0x4C when it trails) and the
// weight 3000 above 1800, 2000 above 900, else 1000.
void add_score_situation(ContextPointer context, uint32_t team) {
    constexpr uint32_t kAccumulator = 0x0C2E2098;   // s16
    constexpr uint32_t kOpponent = 0x01;            // s8 in the team record
    constexpr uint32_t kFactors = 0x40;             // floats; entries 2 (leading) and 3 used
    constexpr uint32_t kFactorLeading = 2, kFactorOther = 3;
    constexpr uint32_t kClock = 0x30;               // s32 in the match state
    constexpr int32_t kEarly = 1800, kLate = 900;
    const uint32_t side = team & 0xFF;
    const auto clock = [&] { return load<int32_t>(MatchContext(context).match_state() + kClock); };
    const auto score = [&](uint32_t slotSide) {   // the slot's +0x0E byte, as the closeness test loads it
        return MatchRecord(context).slot_at(slotSide) + SlotRecord::kCounter;
    };
    const uint32_t opponent =
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(MatchContext(context).team(side) + kOpponent)));
    const int32_t difference = static_cast<int32_t>(load<uint8_t>(score(side))) - load<uint8_t>(score(opponent));
    int32_t weight;
    uint32_t factor = kFactorOther;
    if (!((difference >= 0 ? difference : -difference) > 1)) {
        if (clock() > kEarly)
            weight = 1500;
        else if (clock() > kLate)
            weight = 3000;
        else if (clock() != 0)
            weight = 4500;
        else
            weight = 15000;
    } else {
        // Signed scores compared unsigned, as the original does.
        const uint32_t own = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(score(side))));
        const uint32_t theirs = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(score(opponent))));
        if (own > theirs) factor = kFactorLeading;
        if (clock() > kEarly)
            weight = 3000;
        else if (clock() > kLate)
            weight = 2000;
        else
            weight = 1000;
    }
    const uint32_t record = MatchContext(context).team(side);
    const int32_t sum = load<int16_t>(kAccumulator);
    const int32_t amount = static_cast<int32_t>(op_ftrc(load<float>(record + kFactors + 4 * factor)));
    const int32_t product =
        static_cast<int32_t>(static_cast<int16_t>(weight)) * static_cast<int32_t>(static_cast<int16_t>(amount));
    store<uint16_t>(kAccumulator, static_cast<uint16_t>(sum + product));
}

// team_clear_slot_flags: for both teams, writes each of the eleven player
// positions' index (0..10) into the byte at +0x12 of the player's second
// record, then, for the team whose number is the byte at +8 of `record`, copies
// two of the team's own words (+0x318 and +0x31C) from its slot table, choosing
// the entries by the bytes at +10 and +11 of the team's 12-byte row at 0C16DC5C.
void team_clear_slot_flags(ContextPointer context, uint32_t record) {
    constexpr uint32_t kPositions = 0x183, kRowSelector = 0x11C, kSlotIndices = 0x15B, kSlots = 4;
    constexpr uint32_t kWordA = 0x318, kWordB = 0x31C, kPlayerSlot = 0x12;
    constexpr uint32_t kRows = 0x0C16DC5C, kRowSize = 12;
    constexpr uint32_t kPositionCount = 11, kTeamCount = 2;
    const MatchContext controller(context);
    for (uint32_t team = 0; team < kTeamCount; ++team) {
        const uint32_t rec = controller.team(team);
        for (uint32_t slot = 0; slot < kPositionCount; ++slot) {
            const uint32_t player = controller.player(static_cast<uint32_t>(load<int8_t>(rec + kPositions + slot)));
            store<uint8_t>(load<uint32_t>(player + kPlayerExtra) + kPlayerSlot, static_cast<uint8_t>(slot));
        }
        if (load<uint8_t>(record + 8) != team) continue;
        const uint32_t row = kRows + kRowSize * static_cast<uint32_t>(load<int8_t>(rec + kRowSelector));
        const auto slot_word = [&](uint32_t column) {
            const uint32_t selected = load<uint8_t>(row + column);
            const uint32_t index = static_cast<uint32_t>(load<int8_t>(rec + kSlotIndices + selected));
            return load<uint32_t>(rec + kSlots + 4 * index);
        };
        store<uint32_t>(rec + kWordA, slot_word(10));
        store<uint32_t>(rec + kWordB, slot_word(11));
    }
}

// team_sync_slot_refs: the same kind of bookkeeping driven by the float at +0x20 of
// `record` (its sign picks which of the team's two selector bytes, +0x3A or
// +0x3B, chooses the 5-byte row of one of two tables at 0C16DDA2 / 0C16DDE3).
// For the team of `record` the three slot words are copied in the order the
// row lists them and their low bytes stored at +0x19, +0x1A and +0x18 of
// `record`; the other team only takes the row's second entry.
void team_sync_slot_refs(ContextPointer context, uint32_t record) {
    constexpr uint32_t kSlotIndices = 0x15B, kSlots = 4, kRowSelector = 0x11C;
    constexpr uint32_t kMirror = 0x318, kWord = 0x31C;
    constexpr uint32_t kSelectorPositive = 0x3A, kSelectorOther = 0x3B;
    constexpr uint32_t kRowsA = 0x0C16DDA2, kRowsB = 0x0C16DDE3, kRowSize = 5;
    constexpr uint32_t kTeamCount = 2;
    const MatchContext controller(context);
    for (uint32_t team = 0; team < kTeamCount; ++team) {
        const uint32_t rec = controller.team(team);
        store<uint32_t>(rec + kMirror, load<uint32_t>(rec + kSlots));
        const bool positive = load<float>(record + 0x20) > 0.0f;
        const int8_t selector = load<int8_t>(rec + (positive ? kSelectorPositive : kSelectorOther));
        const uint32_t row =
            (selector == 0 ? kRowsA : kRowsB) + kRowSize * static_cast<uint32_t>(load<int8_t>(rec + kRowSelector));
        const auto slot_word = [&](uint32_t column) {
            const uint32_t selected = load<uint8_t>(row + column);
            const uint32_t index = static_cast<uint32_t>(load<int8_t>(rec + kSlotIndices + selected));
            return load<uint32_t>(rec + kSlots + 4 * index);
        };
        if (load<uint8_t>(record + 8) == team) {
            constexpr uint32_t kTargets[] = {0x19, 0x1A, 0x18};
            constexpr uint32_t kColumns[] = {3, 4, 1};
            for (int step = 0; step < 3; ++step) {
                const uint32_t value = slot_word(kColumns[step]);
                store<uint32_t>(rec + kWord, value);
                store<uint8_t>(record + kTargets[step], static_cast<uint8_t>(value));
            }
            store<uint32_t>(rec + kWord, static_cast<uint32_t>(load<int8_t>(record + 0x18)));
        } else {
            store<uint32_t>(rec + kWord, slot_word(2));
        }
    }
}

// replay_restore_positions: copies the three saved float words per player (arrays of 22 at
// 0C29DF48, 0C29DFA0 and 0C29DFF8) into the players' position fields
// (+0x470, +0x474, +0x478), for every player record whose first word is set.
void replay_restore_positions(ContextPointer context) {
    constexpr uint32_t kPlayerCount = 22;
    constexpr uint32_t kSaved[] = {0x0C29DF48, 0x0C29DFA0, 0x0C29DFF8};
    constexpr uint32_t kFields[] = {0x470, 0x474, 0x478};
    const MatchContext controller(context);
    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const uint32_t player = controller.player(i);
        if (load<uint32_t>(player) == 0) continue;
        for (int axis = 0; axis < 3; ++axis) {
            store<uint32_t>(player + kFields[axis], load<uint32_t>(kSaved[axis] + 4 * i));
        }
    }
}

// replay_reset_players: restores the saved per-player state of a replay for the 22
// players: two flag bits (32 and 128) of the word at +0x18 from a word per
// player at 0C29E054, the second record's byte +0x0F from a byte per player at
// 0C29E104, and the word at +0x4CC from the array at 0C29E0AC; then the two
// team records' word at +0x308 from the bytes at 0C29E11A and 0C29E11B.
void replay_reset_players(ContextPointer context) {
    constexpr uint32_t kPlayerCount = 22;
    constexpr uint32_t kFlagBits = 0x0C29E054, kByteFlags = 0x0C29E104, kWords = 0x0C29E0AC;
    constexpr uint32_t kTeamBytes = 0x0C29E11A;
    constexpr uint32_t kFlagsWord = 0x18, kWord = 0x4CC, kTeamWord = 0x308, kPlayerByte = 15;
    constexpr uint32_t kBitA = 32, kBitB = 128;
    const MatchContext controller(context);
    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const uint32_t player = controller.player(i);
        if (load<uint32_t>(player) == 0) continue;
        const uint32_t bits = load<uint32_t>(kFlagBits + 4 * i);
        uint32_t flags = load<uint32_t>(player + kFlagsWord);
        flags = (bits & kBitA) != 0 ? flags | kBitA : flags & ~kBitA;
        store<uint32_t>(player + kFlagsWord, flags);
        flags = load<uint32_t>(player + kFlagsWord);
        flags = (bits & kBitB) != 0 ? flags | kBitB : flags & ~kBitB;
        store<uint32_t>(player + kFlagsWord, flags);
        const uint32_t extra = load<uint32_t>(player + kPlayerExtra);
        store<uint8_t>(extra + kPlayerByte, load<int8_t>(kByteFlags + i) != 0 ? 1 : 0);
        store<uint32_t>(player + kWord, load<uint32_t>(kWords + 4 * i));
    }
    store<int32_t>(controller.team(0) + kTeamWord, load<int8_t>(kTeamBytes));
    store<int32_t>(controller.team(1) + kTeamWord, load<int8_t>(kTeamBytes + 1));
}

// match_ball_zone_update: updates the lateral value of a ball-state record. A limit
// (starting at the float at +8 of the object behind +0x3898 of the world
// record) is raised to a reference float or to the owner's float whenever the
// record's side byte (+0x3C or +0x3D, chosen by the comparison) is 3; the
// record's own value at +0x360 then competes with it, the result is clamped to
// +-52.5 and stored as a float (+0x370), as its truncation (+0x36C) and with
// a copy of +0x35C (+0x374).
void ball_zone_update(ContextPointer context, uint32_t record) {
    constexpr uint32_t kBallPointer = 14488, kBallValue = 8, kReference = 14684;
    constexpr uint32_t kSideA = 60, kSideB = 61;
    constexpr uint32_t kOwnerRecord = 20, kOwnerValue = 88, kOwnerIndex = 126, kOwnerSlot = 14;
    constexpr uint32_t kLateral = 864, kLateralTag = 852, kTag = 872, kClamped = 880, kTruncated = 876;
    constexpr uint32_t kCopySource = 860, kCopyTarget = 884;
    constexpr int8_t kSelected = 3;
    constexpr int8_t kNoOwner = -2;
    constexpr float kLimit = 52.5f;
    const MatchContext controller(context);
    const uint32_t world = load<uint32_t>(context.address + 4);
    const auto side = [&](bool first) { return load<int8_t>(record + (first ? kSideA : kSideB)); };

    float limit = load<float>(load<uint32_t>(world + kBallPointer) + kBallValue);
    const float reference = load<float>(world + kReference);
    if (side(reference > limit) == kSelected) limit = reference;

    const uint32_t owner = load<uint32_t>(context.address + kOwnerRecord);
    const int8_t ownerIndex = load<int8_t>(owner + kOwnerValue + 38);
    static_assert(kOwnerIndex == kOwnerValue + 38, "owner index byte");
    if (ownerIndex != kNoOwner) {
        const uint32_t ownerPlayer = controller.player(static_cast<uint32_t>(static_cast<int32_t>(ownerIndex)));
        if (load<int8_t>(ownerPlayer + kOwnerSlot) != load<int8_t>(record)) {
            const float value = load<float>(owner + kOwnerValue);
            if (side(value > limit) == kSelected) limit = value;
        }
    }

    uint32_t tag = 0xFFFFFFFEu;    // -2: no tag
    float lateral;
    const float own = load<float>(record + kLateral);
    if (side(own > 0.0f) == kSelected) {
        const float candidate = load<float>(record + kLateral);
        if (side(candidate > limit) == kSelected) {
            tag = load<uint32_t>(record + kLateralTag);
            lateral = load<float>(record + kLateral);
        } else {
            lateral = limit;
        }
    } else if (side(limit > 0.0f) == kSelected) {
        lateral = limit;
    } else {
        lateral = 0.0f;
    }
    store<uint32_t>(record + kTag, tag);

    float clamped;
    if (-kLimit > lateral)
        clamped = -kLimit;
    else if (lateral > kLimit)
        clamped = kLimit;
    else
        clamped = lateral;
    store<float>(record + kClamped, clamped);
    store<float>(record + kTruncated, static_cast<float>(static_cast<int32_t>(op_ftrc(clamped))));
    store<uint32_t>(record + kCopyTarget, load<uint32_t>(record + kCopySource));
}

// match_track_pos: fetches the x/z pair of entry `index` (relative to the
// track's first entry, the word at +4) of an event track into the two output
// words. An index past the track's end (the word at +8) first asks the track
// to extend (0C072A3C) unless its mode (+0x14) is 15, then takes the last
// entry. Returns 0 only when the track had to be extended and that failed.
int32_t track_position(uint32_t track, uint32_t index, uint32_t outputA, uint32_t outputB) {
    constexpr uint32_t kFirst = 4, kEnd = 8, kMode = 20;
    constexpr uint32_t kExtend = 0x0C072A3C, kEntryXZ = 0x0C070F2E;
    constexpr int32_t kFixedMode = 15;
    // Saved r12, r13, pr and copies of the two output pointers.
    GuestFrame frame(20);
    store<uint32_t>(frame[4], outputA);
    store<uint32_t>(frame[0], outputB);
    index += load<uint32_t>(track + kFirst);
    if (static_cast<int32_t>(index) <= load<int32_t>(track + kEnd)) {
        call_game(kEntryXZ, track, index, outputA, outputB);
        return 1;
    }
    uint32_t extended = 1;
    if (load<int32_t>(track + kMode) != kFixedMode) {
        extended = call_game<uint32_t>(kExtend, track, index - load<uint32_t>(track + kEnd));
    }
    call_game(kEntryXZ, track, load<uint32_t>(track + kEnd), outputA, outputB);
    return load<int32_t>(track + kMode) == kFixedMode || extended != 0 ? 1 : 0;
}

// match_track_point: the same lookup with one output, the x/z
// pair stored as two consecutive floats; the entry is fetched into a local
// pair first.
int32_t track_point(uint32_t track, uint32_t index, uint32_t output) {
    constexpr uint32_t kFirst = 4, kEnd = 8, kMode = 20;
    constexpr uint32_t kExtend = 0x0C072A3C, kEntryXZ = 0x0C070F2E;
    constexpr int32_t kFixedMode = 15;
    // Three saved registers, pr and the local pair.
    GuestFrame frame(24);
    const auto fetch = [&](uint32_t entry) {
        call_game(kEntryXZ, track, entry, frame[0], frame[4]);
        store<float>(output, load<float>(frame[0]));
        store<float>(output + 4, load<float>(frame[4]));
    };
    index += load<uint32_t>(track + kFirst);
    if (static_cast<int32_t>(index) <= load<int32_t>(track + kEnd)) {
        fetch(index);
        return 1;
    }
    uint32_t extended = 1;
    if (load<int32_t>(track + kMode) != kFixedMode) {
        extended = call_game<uint32_t>(kExtend, track, index - load<uint32_t>(track + kEnd));
    }
    fetch(load<uint32_t>(track + kEnd));
    return load<int32_t>(track + kMode) == kFixedMode || extended != 0 ? 1 : 0;
}

// player_ease_heading_to_point: an angle for a player record, from the point it is heading
// to. The point is a pair of floats in the player's team record, scaled by
// 3.785 and 52.375 and taken relative to the player's position (+0x470,
// +0x478); the angle function whose address is the first word of the
// controller turns it into an angle, which is compared with the word at +0x84
// of the player's second record and a sixth of the difference is added to that
// word. The second argument is not used.
uint32_t heading_target_angle(ContextPointer context, uint32_t player, uint32_t unusedArgument) {
    constexpr uint32_t kTeamIndex = 14, kPlayerY = 1144, kPlayerX = 1136;
    constexpr uint32_t kWorldPointer = 4, kBallPointer = 14488, kBallValue = 16;
    constexpr uint32_t kSelectorA = 58, kSelectorB = 59, kPoints = 64, kSecondPoint = 12;
    constexpr uint32_t kExtra = 3328, kExtraWord = 132;
    constexpr float kScaleA = 3.7849998f, kScaleB = 52.375f;    // 0x40723D70, 0x42518000
    constexpr float kSteps = 6.0f;
    // Saved r12, r13, fr13..fr15, pr and the copy of the unused second argument (only compared, for T, at the end).
    GuestFrame frame(28);
    store<uint32_t>(frame[0], unusedArgument);
    const MatchContext controller(context);
    const uint32_t teamIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kTeamIndex)));
    const uint32_t team = controller.team(teamIndex);
    const float y = load<float>(player + kPlayerY);
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kWorldPointer) + kBallPointer);
    const bool beyond = y > load<float>(ball + kBallValue);
    const int32_t selector = load<int8_t>(team + (beyond ? kSelectorA : kSelectorB));
    const uint32_t angleFunction = load<uint32_t>(context.address);
    const uint32_t points = team + kPoints;
    float pointA = load<float>(points + 4 * static_cast<uint32_t>(selector));
    float pointB = load<float>(points + kSecondPoint);
    pointA *= kScaleA;
    pointB *= kScaleB;
    const uint32_t extra = load<uint32_t>(player + kExtra);
    const uint32_t base = load<uint32_t>(extra + kExtraWord);
    const float x = load<float>(player + kPlayerX);
    const int32_t angle = call_game<int32_t>(angleFunction, context, pointB - x, pointA - y);
    const int32_t difference = static_cast<int16_t>(static_cast<uint16_t>(static_cast<int16_t>(angle)) - base);
    // The game's integer division helper: the quotient through floats.
    const uint32_t quotient = op_ftrc(static_cast<float>(difference) / kSteps);
    return (quotient + base) & 0xFFFF;
}

// match_reset_player_side_blocks: after player_init_lane_entries_alias re-initialises the AI slot table, resets
// 0C2E6764 to -2, the byte +204 of the controller's +28 record and 0C2E6760,
// and the block +472..+523 of every player's +0xD00 record: two words to -1,
// two to -2, two floats to 0.0, a halfword and the rest of the words to 0.
// The fields' meanings are not established; the stores keep the original's
// order.
void reset_player_side_blocks(ContextPointer context) {
    constexpr uint32_t kInitAiSlots = 0x0C08EADC;     // player_init_lane_entries_alias()
    constexpr uint32_t kWord6764 = 0x0C2E6764, kByte6760 = 0x0C2E6760;
    constexpr uint32_t kRecord28 = 28, kRecordByte = 204;
    constexpr int32_t kUnsetA = -1, kUnsetB = -2;
    constexpr uint32_t kPlayers = 22;
    {
        GuestFrame frame(4);    // pr
        call_game(kInitAiSlots);
    }
    store<int32_t>(kWord6764, kUnsetB);
    store<uint8_t>(load<uint32_t>(context.address + kRecord28) + kRecordByte, 0);
    store<uint8_t>(kByte6760, 0);
    const MatchContext match(context);
    for (uint32_t index = 0; index < kPlayers; ++index) {
        const uint32_t extra = load<uint32_t>(match.player(index) + kPlayerExtra);
        store<int32_t>(extra + 472, 0);
        store<int32_t>(extra + 492, kUnsetA);
        store<int32_t>(extra + 488, kUnsetA);
        store<float>(extra + 516, 0.0f);
        store<float>(extra + 512, 0.0f);
        store<int16_t>(extra + 508, 0);
        store<int32_t>(extra + 496, 0);
        store<int32_t>(extra + 480, 0);
        store<int32_t>(extra + 476, 0);
        store<int32_t>(extra + 484, 0);
        store<int32_t>(extra + 520, 0);
        store<int32_t>(extra + 500, kUnsetB);
        store<int32_t>(extra + 504, kUnsetB);
    }
}

// match_player_rating: a rating of `player` from -3 to 8. A tier from the speed
// float at +0xFC of its team-side record (-2 up to 5, 0 up to 10, 1 up to 15,
// 2 up to 20, else 3) loses 5 near a side line (|z| under 5.66 and |x| past
// 47.06); with no partner recorded at +220 of the team-side record it loses
// 4, otherwise it gains 2 when the partner is within 0.5 and 1 more when
// within 1.5. Then (speed * 100, truncated, as a halfword) mod 6, minus 3, is
// added - a pseudo-random spread - and the result is clamped. What the rating
// decides is not established.
int32_t player_rating(ContextPointer context, uint32_t player) {
    constexpr uint32_t kSpeed = 0xFC;                // float in the team-side record
    constexpr uint32_t kPartner = 220;               // s32 player index in the team-side record, -2: none
    constexpr float kTierLimits[] = {5.0f, 10.0f, 15.0f, 20.0f};
    constexpr int32_t kTierBelowFirst = -2;
    constexpr float kLineZ = 0x1.6A3D70p+2f;         // 5.66 (0x40B51EB8)
    constexpr float kLineX = 0x1.787AE0p+5f;         // 47.06 as the game stores it (0x423C3D70)
    constexpr float kNear = 0.25f, kClose = 2.25f;   // squared distances
    constexpr float kSpreadScale = 100.0f;
    constexpr int32_t kNearLine = -5, kNoPartner = -4, kNearBonus = 2, kCloseBonus = 1;
    constexpr int32_t kNone = -2, kSpread = 6, kSpreadCentre = 3, kLowest = -3, kHighest = 8;

    const uint32_t side_record = load<uint32_t>(player + kPlayerExtra);
    const float speed = load<float>(side_record + kSpeed);
    int32_t rating = 3;
    if (!(speed > kTierLimits[0]))
        rating = kTierBelowFirst;
    else if (!(speed > kTierLimits[1]))
        rating = 0;
    else if (!(speed > kTierLimits[2]))
        rating = 1;
    else if (!(speed > kTierLimits[3]))
        rating = 2;

    if (kLineZ > std::fabs(load<float>(player + kPlayerZ)) && std::fabs(load<float>(player + kPlayerX)) > kLineX) {
        rating += kNearLine;
    }
    if (load<int32_t>(side_record + kPartner) == kNone) {
        rating += kNoPartner;
    } else {
        const uint32_t partner = MatchContext(context).player(load<uint32_t>(side_record + kPartner));
        const float dz = load<float>(partner + kPlayerZ) - load<float>(player + kPlayerZ);
        const float dx = load<float>(partner + kPlayerX) - load<float>(player + kPlayerX);
        // The original keeps a third component, -1.0, and tests it before each length: a negative one means
        // "planar", so the squared length is dx * dx + dz * dz; otherwise it would be its own square.
        const float planar = -1.0f;
        const auto length_squared = [&]() { return 0.0f > planar ? dx * dx + dz * dz : planar * planar; };
        if (!(length_squared() > kNear)) {
            rating += kNearBonus;
        } else if (!(length_squared() > kClose)) {
            rating += kCloseBonus;
        }
    }
    const float scaled = load<float>(side_record + kSpeed) * kSpreadScale;
    const int32_t spread_seed = static_cast<int16_t>(op_ftrc(scaled));
    rating = static_cast<int32_t>(static_cast<uint32_t>(rating) +
                                  static_cast<uint32_t>(game_mod(spread_seed, kSpread) - kSpreadCentre));
    const int32_t clamped = static_cast<int16_t>(rating);
    if (!(clamped >= kLowest)) return kLowest;
    return clamped > kHighest ? kHighest : clamped;
}

// player_set_default_heading_window: opens the heading window of `record` symmetrically: the lower bound (s16 +0x42) to
// -1820 and the upper bound (s16 +0x40) to +1820 (about 10 degrees in 1/65536 turns; see team_fit_heading_window).
void set_default_heading_window(uint32_t record) {
    constexpr uint32_t kRecordUpper = 0x40, kRecordLower = 0x42;     // s16
    constexpr int16_t kHalfWindow = 1820;
    store<int16_t>(record + kRecordLower, -kHalfWindow);
    store<int16_t>(record + kRecordUpper, kHalfWindow);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0E1AA0, team_find_nearest_member, game::match::team_find_nearest_member)
VS2_GAME_FUNCTION(0x0C0E1B1A, team_find_nearest_excl1, game::match::team_find_nearest_excl1)
VS2_GAME_FUNCTION(0x0C0E1BA8, team_find_nearest_excl2, game::match::team_find_nearest_excl2)
VS2_GAME_FUNCTION(0x0C0FF0E8, team_clear_round_flags, game::match::team_clear_round_flags)
VS2_GAME_FUNCTION(0x0C0FF130, match_ball_state_sync, game::match::ball_state_sync)
VS2_GAME_FUNCTION(0x0C0E17F2, map_cell_flags_at, game::match::map_cell_flags_at)
VS2_GAME_FUNCTION(0x0C072030, match_position_outside_window, game::match::position_outside_window)
VS2_GAME_FUNCTION(0x0C0945D6, match_add_score_part, game::match::add_score_part)
VS2_GAME_FUNCTION(0x0C0944D0, match_add_score_situation, game::match::add_score_situation)
VS2_GAME_FUNCTION(0x0C0F0C58, team_clear_slot_flags, game::match::team_clear_slot_flags)
VS2_GAME_FUNCTION(0x0C0F130C, team_sync_slot_refs, game::match::team_sync_slot_refs)
VS2_GAME_FUNCTION(0x0C0D18A4, replay_restore_positions, game::match::replay_restore_positions)
VS2_GAME_FUNCTION(0x0C0D1AC2, replay_reset_players, game::match::replay_reset_players)
VS2_GAME_FUNCTION(0x0C071DB2, match_track_pos, game::match::track_position)
VS2_GAME_FUNCTION(0x0C071E08, match_track_point, game::match::track_point)
VS2_GAME_FUNCTION(0x0C0E3584, player_ease_heading_to_point, game::match::heading_target_angle)
VS2_GAME_FUNCTION(0x0C0FF1A8, match_ball_zone_update, game::match::ball_zone_update)
VS2_GAME_FUNCTION(0x0C0B59EA, match_reset_player_side_blocks, game::match::reset_player_side_blocks)
VS2_GAME_FUNCTION(0x0C0F7D46, match_player_rating, game::match::player_rating)
VS2_GAME_FUNCTION(0x0C0F0C4A, player_set_default_heading_window, game::match::set_default_heading_window)
