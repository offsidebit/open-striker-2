// AI checks that read the caller's context object (r14): the active-slot owner tests, the ball/owner lookups and the
// player-pair distance. Offsets are written out; the meaning of several fields is not established.
#include <cmath>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

float game_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

constexpr uint32_t kContextWorld = 4;         // pointer to the world record
constexpr uint32_t kContextMatch = 8;         // pointer to the match state record
constexpr uint32_t kContextSlotBase = 12;     // base of 36-byte slot records (first at +36)
constexpr uint32_t kContextActive = 16;       // pointer to the active-slot record (word at +16: slot number)
constexpr uint32_t kContextCurrent = 52;      // pointer to the current record (word at +48: a frame counter)
constexpr uint32_t kContextRecordArray = 76;  // inline array of record pointers
constexpr uint32_t kContextPlayerArray = 196; // inline array of player record pointers
constexpr uint32_t kSlotStride = 36;
constexpr uint32_t kSlotFirst = 36;
constexpr uint32_t kMatchOwner = 88;          // match record: word index of the owner
constexpr uint32_t kMatchSecond = 104;        // match record: word index of a second player
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kPlayerPositionX = 1136;   // float
constexpr uint32_t kPlayerPositionZ = 1144;   // float

uint32_t slot_record(uint32_t index, ContextPointer context) {
    return load<uint32_t>(context.address + kContextSlotBase) + kSlotFirst + index * kSlotStride;
}

// Planar distance between two player records' positions; 0 when the squared distance is not above a tiny threshold.
float planar_distance(uint32_t first, uint32_t second) {
    const float dx = load<float>(first + kPlayerPositionX) - load<float>(second + kPlayerPositionX);
    const float dz = load<float>(first + kPlayerPositionZ) - load<float>(second + kPlayerPositionZ);
    float sum = dz * dz;
    sum = dx * dx + sum;
    if (game_float(0x33D6BF94) > sum) return 0.0f;
    return std::sqrt(sum);
}

}  // namespace

// 0 when the slot's byte at +14 is greater than that of the other slot (0 <-> 1); otherwise 2 while the current
// record's frame counter (+48) is below 600, 1 below 1800 and 0 after.
int32_t slot_rank_phase(uint32_t index, ContextPointer context) {
    constexpr int32_t kFirstLimit = 600;
    constexpr int32_t kSecondLimit = 1800;
    const uint32_t slot = index & 0xFF;
    const uint32_t other = slot == 0 ? 1 : 0;
    const uint32_t mine = load<uint8_t>(slot_record(slot, context) + 14);
    const uint32_t theirs = load<uint8_t>(slot_record(other, context) + 14);
    if (mine > theirs) return 0;
    const uint32_t current = load<uint32_t>(context.address + kContextCurrent);
    if (load<int32_t>(current + 48) < kFirstLimit) return 2;
    if (load<int32_t>(load<uint32_t>(context.address + kContextCurrent) + 48) < kSecondLimit) return 1;
    return 0;
}

// When byte +3 of `entry` is 1: returns 1 if the active slot's number (+16) equals the signed byte at +12 of `other`
// and the active record's first word is 1; otherwise clears bytes +0 and +3 of `entry`. Returns 0 when byte +3 is
// not 1 (nothing cleared).
int32_t active_owner_check(uint32_t entry, uint32_t other, ContextPointer context) {
    if (load<uint8_t>(entry + 3) != 1) return 0;
    const uint32_t active = load<uint32_t>(context.address + kContextActive);
    if (load<uint32_t>(active + 16) == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 12)))) {
        if (load<uint32_t>(active) == 1) return 1;
    }
    store<uint8_t>(entry, 0);
    store<uint8_t>(entry + 3, 0);
    return 0;
}

// The match record's owner index unless it is `index` itself; -2 when the match owner test fails.
// Otherwise the word at +60 of the match record, or its word at +80 when that is -2.
int32_t find_player_index(uint32_t index, ContextPointer context) {
    constexpr uint32_t kMatchOwnerFunction = 0x0C0E4BD8;  // player_check_match_owner
    GuestFrame frame(8);   // pr and one local
    if (load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + kMatchOwner) != index) {
        if (call_game<uint32_t>(kMatchOwnerFunction) != 0) {
            const uint32_t match = load<uint32_t>(context.address + kContextMatch);
            if (static_cast<int32_t>(load<uint32_t>(match + 60)) != -2) {
                return static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + 60));
            }
            return static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + 80));
        }
    }
    return -2;
}

// The signed byte at +0 of the player the match's owner index selects when that player's word at +740 has any of
// the bits 0x1C set; -2 otherwise.
int32_t match_owner_byte(ContextPointer context) {
    constexpr uint32_t kStatusWord = 740;
    constexpr uint32_t kStatusMask = 0x1C;
    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    const uint32_t owner = load<uint32_t>(match + kMatchOwner);
    const uint32_t player = load<uint32_t>(context.address + kContextRecordArray + owner * 4);
    if ((load<uint32_t>(player + kStatusWord) & kStatusMask) == 0) return -2;
    return load<int8_t>(player);
}

// 1 when `slot`'s signed byte at +12 is the number of the active record and that record's first word is 1.
int32_t slot_is_active(uint32_t slot, ContextPointer context) {
    const uint32_t active = load<uint32_t>(context.address + kContextActive);
    if (load<uint32_t>(active + 16) != static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(slot + 12)))) return 0;
    return load<uint32_t>(active) == 1 ? 1 : 0;
}

// Adds the signed score byte of a three-level table to the half-word at `sum_address`. The table is selected by the
// player's signed byte at +16 and its profile's byte at +176, the cell by `row` and `column`.
void add_table_score(uint32_t player, uint32_t row, uint32_t column, uint32_t sum_address) {
    constexpr uint32_t kProfileOffset = 3328;
    constexpr uint32_t kKindOffset = 16;
    constexpr uint32_t kProfileKind = 176;
    constexpr uint32_t kTables = 0x0C12CF10;   // words indexed by the player's kind byte
    const uint32_t profile = load<uint32_t>(player + kProfileOffset);
    const int32_t kind = load<int8_t>(player + kKindOffset);
    const uint32_t table = load<uint32_t>(kTables + static_cast<uint32_t>(kind) * 4);
    const int32_t group = load<int8_t>(profile + kProfileKind);
    const uint32_t cell = table + static_cast<uint32_t>(group) * 5 + (row & 0xFF) * 20 + (column & 0xFF);
    const int32_t sum = load<int16_t>(sum_address);
    store<uint16_t>(sum_address, static_cast<uint16_t>(sum + load<int8_t>(cell)));
}

// Planar distance between the two players the match record names: the first is the one at the match's +80 word (+176
// when that word is not -2 and the value `value_address` points to is 6 or 13), the second is reached through the
// record at context+76 indexed by the match's +104 word (its word +4 is the player index). 0 below a tiny threshold.
float player_pair_distance(uint32_t value_address, ContextPointer context) {
    constexpr uint32_t kAlternateFirst = 176;
    constexpr uint32_t kDefaultFirst = 80;
    constexpr int32_t kNoneSelected = -2;
    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    const int32_t selector = static_cast<int32_t>(load<uint32_t>(match + kAlternateFirst));
    const uint32_t state = load<uint32_t>(value_address);
    uint32_t first_offset = kDefaultFirst;
    if (selector != kNoneSelected && (state == 6 || state == 13)) first_offset = kAlternateFirst;
    const uint32_t first_index = load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + first_offset);
    const uint32_t second_index = load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + kMatchSecond);
    const uint32_t first = load<uint32_t>(context.address + kContextPlayerArray + first_index * 4);
    const uint32_t holder = load<uint32_t>(context.address + kContextRecordArray + second_index * 4);
    const uint32_t second = load<uint32_t>(context.address + kContextPlayerArray + load<uint32_t>(holder + 4) * 4);
    return planar_distance(first, second);
}

// Whether the ball lies away from the touchlines and the player the holder describes is far from the goal line:
// 0 when the ball's |z| (+16) is below 16.1 or |x| (+8) below 33.37; 1 when the holder's byte +8 is 2; otherwise the
// first player's |z| must reach 16.1 and |x| 36.07, in which case a timed-gate helper is called (its result is not
// used) before returning 1.
int32_t away_from_lines(uint32_t holder, ContextPointer context) {
    constexpr uint32_t kHolderPlayerSlot = 15;
    constexpr uint32_t kPlayerSlotWord = 812;
    constexpr uint32_t kTimedGateFunction = 0x0C0E3828;
    GuestFrame frame(12);   // r13, r12 and pr
    const uint32_t player = load<uint32_t>(holder);
    const uint32_t slot_pointer = load<uint32_t>(context.address + kContextRecordArray +
                                                 static_cast<uint32_t>(load<int8_t>(player + kHolderPlayerSlot)) * 4);
    const float limit = game_float(0x4180CCCC);
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
    if (limit > std::fabs(load<float>(ball + 16))) return 0;
    const uint32_t ball_again = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
    if (game_float(0x42057AE1) > std::fabs(load<float>(ball_again + 8))) return 0;
    if (load<uint8_t>(holder + 8) == 2) return 1;
    const uint32_t other =
        load<uint32_t>(context.address + kContextPlayerArray + load<uint32_t>(slot_pointer + kPlayerSlotWord) * 4);
    if (limit > std::fabs(load<float>(other + kPlayerPositionZ))) return 0;
    if (game_float(0x421047AE) > std::fabs(load<float>(other + kPlayerPositionX))) return 0;
    call_game<void>(kTimedGateFunction, player, static_cast<int32_t>(load<int8_t>(other + 12)), 90, 30);
    return 1;
}

// 1 for a holder whose record's role byte (+18 of the record at holder+4's +628 pointer) is 7. Otherwise 1 only when
// the state helper (byte +766 >= 71) holds, bit 10 of the player's word +24 is set and its id (+68) is neither 679
// nor 680.
int32_t is_active_chaser(uint32_t holder) {
    constexpr uint32_t kRecordOffset = 628;
    constexpr uint32_t kRoleOffset = 18;
    constexpr uint32_t kStateHelperFunction = 0x0C09CB84;
    GuestFrame frame(8);   // r13 and pr
    const uint32_t player = load<uint32_t>(holder);
    const uint32_t record = load<uint32_t>(load<uint32_t>(holder + 4) + kRecordOffset);
    if (load<uint8_t>(record + kRoleOffset) == 7) return 1;
    if (call_game<uint32_t>(kStateHelperFunction, holder) == 0) return 0;
    if ((((load<uint32_t>(player + 24) >> 8) >> 2) & 1) == 0) return 0;
    const uint32_t id = load<uint16_t>(player + 68);
    return id != 679 && id != 680 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07EF50, ai_slot_rank_phase, game::player::slot_rank_phase)
VS2_GAME_FUNCTION(0x0C07E5F6, ai_active_owner_check, game::player::active_owner_check)
VS2_GAME_FUNCTION(0x0C09DF30, ai_active_slot_index, game::player::find_player_index)
VS2_GAME_FUNCTION(0x0C094F76, ai_match_owner_byte, game::player::match_owner_byte)
VS2_GAME_FUNCTION(0x0C07E844, ai_slot_is_active, game::player::slot_is_active)
VS2_GAME_FUNCTION(0x0C07E4C8, ai_add_table_score, game::player::add_table_score)
VS2_GAME_FUNCTION(0x0C095248, ai_player_pair_distance, game::player::player_pair_distance)
VS2_GAME_FUNCTION(0x0C0A1F58, ai_ball_away_from_lines, game::player::away_from_lines)
VS2_GAME_FUNCTION(0x0C0A3F50, ai_is_active_chaser, game::player::is_active_chaser)
