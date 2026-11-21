// Leaf tests and small updates on AI records that read the caller's context object (r14).
#include <cmath>
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextActive = 16;
constexpr uint32_t kContextBlock = 20;
constexpr uint32_t kContextEntryTable = 56;    // words indexed by a half-word id: pointers to entries
constexpr uint32_t kContextRecordArray = 76;
constexpr uint32_t kContextPlayerArray = 196;
constexpr uint32_t kPlayerProfile = 3328;
constexpr uint32_t kWorldBall = 14488;
constexpr int32_t kNone = -2;

constexpr uint32_t kPendingState = 152;    // word: 1 while a pending request is stored
constexpr uint32_t kPendingFlag = 156;     // byte
constexpr uint32_t kPendingCount = 164;    // word (-1 when idle)
constexpr uint32_t kPendingValue = 172;    // word
constexpr uint32_t kProfileFlag185 = 185;  // byte cleared in each player's profile
constexpr uint32_t kPlayerSlots = 22;      // players visited by the pending-clear loop

}  // namespace

// Whether an AI record is in play (1) or not (0). Not in play when its state (+4) is 10, its player word (+80) or its
// words +60 and +188 are not the "none" marker -2 as required, or the context's marker bytes/words are not all -2.
// Otherwise in play when the player's float +1184 exceeds the float +956 of its profile, or when the entry the
// player's half-word +68 selects has a type byte (+17) outside the excluded set.
int32_t record_in_play(uint32_t record, ContextPointer context) {
    if (load<int32_t>(record + 4) == 10) return 0;
    if (static_cast<int32_t>(load<uint32_t>(record + 80)) == kNone) return 0;
    const uint32_t player = load<uint32_t>(context.address + kContextPlayerArray + load<uint32_t>(record + 80) * 4);
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + kContextEntryTable) +
                                          static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + 68))) * 4);
    if (static_cast<int32_t>(load<uint32_t>(record + 60)) != kNone) return 0;
    const uint32_t block = load<uint32_t>(context.address + kContextBlock);
    if (load<int8_t>(block + 126) != kNone) return 0;
    if (load<int8_t>(load<uint32_t>(context.address + kContextBlock) + 127) != kNone) return 0;
    const uint32_t active = load<uint32_t>(context.address + kContextActive);
    if (static_cast<int32_t>(load<uint32_t>(active + 24)) != kNone) return 0;
    if (static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kContextActive) + 20)) != kNone) return 0;
    if (static_cast<int32_t>(load<uint32_t>(record + 188)) != kNone) return 0;
    const float limit = load<float>(load<uint32_t>(player + kPlayerProfile) + 956);
    if (load<float>(player + 1184) > limit) return 1;
    switch (load<uint8_t>(entry + 17)) {
        case 17: case 4: case 5: case 11: case 12: case 25: case 38: case 39:
        case 43: case 44: case 48: case 49: case 57: case 59:
            return 0;
        default:
            return 1;
    }
}

// Marks `record` (+11 = 8) when the world's counters say it is due and returns that as 0/1. Returns 0 at once for a
// record whose byte +10 is 1. A word of 0 at +148 means "due when the world's words +4 and +8 are equal", anything
// else "due when the world's word +4 exceeds it".
int32_t record_due(uint32_t record, ContextPointer context) {
    constexpr uint32_t kDueLimit = 148;
    if (load<uint8_t>(record + 10) == 1) return 0;
    int32_t due;
    if (load<int32_t>(record + kDueLimit) == 0) {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        due = load<uint32_t>(world + 4) == load<uint32_t>(world + 8) ? 1 : 0;
    } else {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        due = load<int32_t>(world + 4) > load<int32_t>(record + kDueLimit) ? 1 : 0;
    }
    if (due != 0) store<uint8_t>(record + 11, 8);
    return due;
}

// Clears the pending request of `record` and the byte at +185 of every player's profile.
static void clear_pending_request(uint32_t record, ContextPointer context) {
    store<uint32_t>(record + kPendingState, 0);
    store<int32_t>(record + kPendingCount, -1);
    store<uint8_t>(record + kPendingFlag, 0);
    for (uint32_t offset = 0; offset < kPlayerSlots * 4; offset += 4) {
        const uint32_t player = load<uint32_t>(context.address + kContextPlayerArray + offset);
        const uint32_t profile = load<uint32_t>(player + kPlayerProfile);
        store<uint8_t>(profile + kProfileFlag185, 0);
    }
}

void clear_pending(uint32_t record, ContextPointer context) {
    clear_pending_request(record, context);
}

// Clears the pending request unless it already holds `value`.
void clear_pending_unless(uint32_t record, uint32_t value, ContextPointer context) {
    if (load<uint32_t>(record + kPendingValue) == value) return;
    clear_pending_request(record, context);
}

// Stores a pending request (state 1, `count`, `value`, zero flag word at +168) when `count` is positive; otherwise
// clears the pending request.
void set_pending(uint32_t record, uint32_t value, int32_t count, ContextPointer context) {
    if (count > 0) {
        store<uint32_t>(record + kPendingState, 1);
        store<int32_t>(record + kPendingCount, count);
        store<uint32_t>(record + kPendingValue, value);
        store<uint32_t>(record + 168, 0);
        return;
    }
    clear_pending_request(record, context);
}

// 0 for the entry codes 16 (when bit 1 of the record's flags word +24 is clear) and 12 (when it is set), else 1; the
// code is the low byte of the word at +100 of the entry the record's half-word +68 selects.
int32_t entry_code_blocked(uint32_t record, ContextPointer context) {
    const int32_t id = load<int16_t>(record + 68);
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + kContextEntryTable) +
                                          static_cast<uint32_t>(id) * 4);
    const uint32_t code = load<uint32_t>(entry + 100) & 0xFF;
    const uint32_t bit = (load<uint32_t>(record + 24) >> 1) & 1;
    if (bit == 0) return code == 16 ? 0 : 1;
    return code == 12 ? 0 : 1;
}

// Absolute difference between the float at +836 of the record the player's slot byte (+14) selects and the ball's
// float at +8.
float ball_offset_abs(uint32_t player, ContextPointer context) {
    constexpr uint32_t kReferenceFloat = 836;
    const uint32_t selected = load<uint32_t>(context.address + kContextRecordArray +
                                             static_cast<uint32_t>(load<int8_t>(player + 14)) * 4);
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
    float difference = load<float>(selected + kReferenceFloat);
    difference = difference - load<float>(ball + 8);
    return std::fabs(difference);
}

// Whether the entry `entry` (second argument) is eligible: its word +100 must be 16 or 12, then its type byte (+17)
// decides, partly through its id (word +0): types 4, 5, 12, 25, 69 and 10 always qualify; the others only for the
// id sets below (types 11 and 8 qualify for every id except their excluded ones). Everything else is rejected.
int32_t entry_type_eligible(uint32_t /*unused*/, uint32_t entry) {
    constexpr uint32_t kRoleOffset = 100;
    constexpr uint32_t kTypeOffset = 17;
    const uint32_t role = load<uint32_t>(entry + kRoleOffset);
    if (role != 16 && role != 12) return 0;
    const uint32_t type = load<uint8_t>(entry + kTypeOffset);
    const int32_t id = load<int32_t>(entry);
    const auto in_list = [&](std::initializer_list<int32_t> ids) {
        for (const int32_t candidate : ids) {
            if (id == candidate) return true;
        }
        return false;
    };
    switch (type) {
        case 4: case 5: case 12: case 25: case 69: case 10:
            return 1;
        case 11:
            return in_list({110, 111}) ? 0 : 1;
        case 8:
            return in_list({48, 345, 346, 347, 348}) ? 0 : 1;
        case 7:
            return in_list({59, 60}) ? 1 : 0;
        case 61:
            return in_list({275, 282, 283, 284, 286, 882, 883, 884, 268, 269, 270}) ? 1 : 0;
        case 62:
            return id == 287 ? 1 : 0;
        case 59:
            return in_list({95, 96, 97, 98, 99, 100}) ? 1 : 0;
        case 57:
            return in_list({84, 85, 86}) ? 1 : 0;
        default:
            return 0;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C096C4C, ai_record_in_play, game::player::record_in_play)
VS2_GAME_FUNCTION(0x0C09D58E, ai_record_due, game::player::record_due)
VS2_GAME_FUNCTION(0x0C06899A, ai_entry_type_eligible, game::player::entry_type_eligible)
VS2_GAME_FUNCTION(0x0C096E72, ai_clear_pending, game::player::clear_pending)
VS2_GAME_FUNCTION(0x0C096EA0, ai_clear_pending_unless, game::player::clear_pending_unless)
VS2_GAME_FUNCTION(0x0C096EEA, ai_set_pending, game::player::set_pending)
VS2_GAME_FUNCTION(0x0C0B1088, ai_entry_code_blocked, game::player::entry_code_blocked)
VS2_GAME_FUNCTION(0x0C0B1068, ai_ball_offset_abs, game::player::ball_offset_abs)
