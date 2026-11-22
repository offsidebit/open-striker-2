// Small AI helpers: type classifiers, pair midpoints, slot lookup and time-left estimates.
//
// Several of these read the "current object" the caller left in r14 (a ContextPointer here); its fields are named by
// offset only, because what the record is has not been established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kObjectTypeOffset = 0x11;      // byte in the record a player points to: object type code
constexpr uint32_t kRangeFlagFunction = refs::kRangeFlag;
constexpr uint32_t kEntryLookupFunction = refs::kEntryLookup;
constexpr uint32_t kEnterStateFunction = refs::kEnterState;
constexpr uint32_t kScanZoneFunction = refs::kScanZone;

// Pair table shared with pair_metric (ai/state.cpp), see player.h.
constexpr uint32_t kPairTable = refs::kPairTable;
constexpr uint32_t kSlotMaskTable = refs::kSlotMaskTable;
constexpr uint32_t kPlayerSlotMask = 0x20;       // word in the player: bit set of active slots
constexpr uint32_t kSlotArray = refs::kSlotArray;
constexpr uint32_t kSlotStride = refs::kSlotStride;
constexpr uint32_t kSlotX = 0x30;
constexpr uint32_t kSlotZ = 0x38;

}  // namespace

// Priority 1..3 for a (type id, side) pair: 2 for a fixed set of ids, 3 for id 10, and for the 318..325 range it
// depends on the side argument. Anything else is 1.
int32_t type_priority(uint32_t /*unused*/, uint32_t typeRecord, uint32_t side) {
    const uint32_t type = load<uint32_t>(typeRecord);
    const uint32_t flag = side & 0xFF;
    switch (type) {
        case 4: case 5: case 8: case 9: case 42: case 43: case 11: case 455:
            return 2;
        case 10:
            return 3;
        case 318: case 319: case 320: case 321:
            return (flag == 0 || flag == 1) ? 2 : 1;
        case 322: case 323: case 324: case 325:
            return flag == 1 ? 2 : 1;
        default:
            return 1;
    }
}

// Midpoint (x, z) of the two slots of a pair-table row, or the single slot's position when both indices are equal.
// Returns 0 when the player's slot mask does not include the row's second slot.
int32_t pair_midpoint(uint32_t player, uint32_t pairIndex, uint32_t outX, uint32_t outZ) {
    constexpr float kHalf = 0.5f;
    const uint32_t row = kPairTable + pairIndex * 8;
    const uint32_t first = load<uint32_t>(row);
    const uint32_t second = load<uint32_t>(row + 4);
    if ((load<uint32_t>(kSlotMaskTable + second * 4) & load<uint32_t>(player + kPlayerSlotMask)) == 0) return 0;
    const uint32_t slotA = player + kSlotArray + first * kSlotStride;
    float x = load<float>(slotA + kSlotX);
    float z = load<float>(slotA + kSlotZ);
    if (first != second) {
        const uint32_t slotB = player + kSlotArray + second * kSlotStride;
        x = (x + load<float>(slotB + kSlotX)) * kHalf;
        z = (z + load<float>(slotB + kSlotZ)) * kHalf;
    }
    store<float>(outX, x);
    store<float>(outZ, z);
    return 1;
}

// The same pair-table lookup in three dimensions: (x, y, z) of the row's first slot, or the midpoint of both slots
// when they differ; the third output pointer is the caller's fifth argument. Returns 0 (writing nothing) when the
// player's slot mask does not include the row's second slot.
int32_t pair_midpoint3(uint32_t player, uint32_t pairIndex, uint32_t outX, uint32_t outY) {
    constexpr float kHalf = 0.5f;
    constexpr uint32_t kSlotY = 0x34;
    const uint32_t outZ = stack_argument(0);
    const uint32_t row = kPairTable + pairIndex * 8;
    const uint32_t second = load<uint32_t>(row + 4);
    if ((load<uint32_t>(kSlotMaskTable + second * 4) & load<uint32_t>(player + kPlayerSlotMask)) == 0) return 0;
    const uint32_t first = load<uint32_t>(row);
    const uint32_t slotA = player + kSlotArray + first * kSlotStride;
    float x = load<float>(slotA + kSlotX);
    float y = load<float>(slotA + kSlotY);
    float z = load<float>(slotA + kSlotZ);
    if (first != second) {
        const uint32_t slotB = player + kSlotArray + second * kSlotStride;
        x = (x + load<float>(slotB + kSlotX)) * kHalf;
        y = (y + load<float>(slotB + kSlotY)) * kHalf;
        z = (z + load<float>(slotB + kSlotZ)) * kHalf;
    }
    store<float>(outX, x);
    store<float>(outY, y);
    store<float>(outZ, z);
    return 1;
}

// Mode word (+0x4C of the context's +8 record): when the player's id byte (+0x0C) matches it, it is reset to -2 if
// that id also equals the record's +0x3C, otherwise it takes the +0x3C value. `flag` of zero skips this. Always
// clears the byte at +0x2F4 of the record the player points to at +0xD00.
void set_mode_flag(uint32_t player, uint32_t flag, ContextPointer context) {
    constexpr uint32_t kModeOffset = 0x4C;
    constexpr uint32_t kReferenceOffset = 0x3C;
    if (flag != 0) {
        const uint32_t id = static_cast<uint32_t>(load<int8_t>(player + 0x0C));
        const uint32_t record = load<uint32_t>(context.address + 8);
        if (load<uint32_t>(record + kModeOffset) == id) {
            const uint32_t again = load<uint32_t>(context.address + 8);
            if (load<uint32_t>(again + kReferenceOffset) == id) {
                store<uint32_t>(again + kModeOffset, 0xFFFFFFFEu);
            } else {
                const uint32_t third = load<uint32_t>(context.address + 8);
                store<uint32_t>(third + kModeOffset, load<uint32_t>(third + kReferenceOffset));
            }
        }
    }
    store<uint8_t>(Player(player).team() + 0x2F4, 0);
}

// Slot index 0..37 of a player object id in 508..544 (ids 520..524 and everything outside the range have none: 0).
int32_t slot_from_id(uint32_t id) {
    static constexpr uint8_t kSlots[37] = {6,  7,  11, 12, 13, 14, 15, 16, 17, 5,  1,  4,  0,  0,  0,  0, 0,
                                           18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34,
                                           35, 36, 37};
    const uint32_t index = id - 508;
    return index < 37 ? kSlots[index] : 0;
}

// Time left (in the entry's u16 time units, as float) of the entry the lookup finds for the two arguments, relative to
// `now`; 1.0 if the range check of the first argument passes, 0.0 if the entry is not in the future.
float time_left(uint32_t object, uint32_t key, float now) {
    GuestFrame frame(12);  // saved fr15 and pr, one local
    if (call_game<int32_t>(kRangeFlagFunction, object, key, now) == 1) return 1.0f;
    const float stamp = static_cast<float>(load<uint16_t>(key + 4));
    if (now > stamp) return 0.0f;
    return stamp - now;
}

// Integer (truncated) result of (entry time - key's float at +0x4A0) / key's float at +0x4A8, where the entry is
// looked up from the two arguments and its time is the u16 at +4. 1 when the range check of `key` passes.
int32_t steps_until_entry(uint32_t object, uint32_t key) {
    GuestFrame frame(12);  // saved r13 and pr, one local
    if (call_game<int32_t>(kRangeFlagFunction, key, key) == 1) return 1;
    const uint32_t entry = call_game<uint32_t>(kEntryLookupFunction, object, key);
    const float time = static_cast<float>(load<uint16_t>(entry + 4));
    const float ratio = (time - load<float>(key + 1184)) / load<float>(key + 1192);
    return static_cast<int32_t>(op_ftrc(ratio));
}

// Copies the floats at +0x470 and +0x478 of the context's +0x128 record to out[0], out[1], after two lookups whose
// results are not used (the second is made with the entry's u16 time and may have side effects).
void store_context_pair(uint32_t out, uint32_t a, uint32_t b, ContextPointer context) {
    GuestFrame frame(20);  // saved r13 and pr, three locals
    constexpr uint32_t kSideEffectFunction = 0x0C0DA91A;
    const uint32_t entry = call_game<uint32_t>(kEntryLookupFunction, a, b);
    const uint32_t record = load<uint32_t>(context.address + 296);  // read between the two calls, as the original
    call_game<void>(kSideEffectFunction, b, static_cast<float>(load<uint16_t>(entry + 4)));
    const float second = load<float>(record + 1144);
    const float first = load<float>(record + 1136);
    store<float>(out, first);
    store<float>(out + 4, second);
}

// Classifies `record` by its type byte: 1 for types 1, 24, 26 (and 23/9, or 17, when the range check of `second`
// passes), 2 for types 2, 3, 13, 14, else 0. Type 17 additionally needs the record's word to lie in 332..334.
int32_t classify_by_type(uint32_t record, uint32_t second) {
    GuestFrame frame(20);  // saved pr, four locals
    const uint32_t type = load<uint8_t>(load<uint32_t>(record) + kObjectTypeOffset);
    switch (type) {
        case 1: case 24: case 26:
            return 1;
        case 23: case 9:
            return call_game<uint32_t>(kRangeFlagFunction, second, second) != 0 ? 1 : 0;
        case 17: {
            const int32_t value = load<int32_t>(load<uint32_t>(record));
            if (value < 332 || value > 334) return 0;
            return call_game<uint32_t>(kRangeFlagFunction, second, second) != 0 ? 1 : 0;
        }
        case 2: case 13: case 14: case 3:
            return 2;
        default:
            return 0;
    }
}

// Starts a state for the player from a record, once: nothing happens when the byte at +0xCC is 1 or the byte at +0xCD
// is 0. The state argument is chosen by the byte at +0xCD (1: record +0x28 with code 125; 4: table lookup with code
// 90; otherwise the same lookup with code 85). Marks +0xCC and returns 1 when it started.
uint32_t start_state_once(uint32_t player, uint32_t record, ContextPointer context) {
    GuestFrame frame(20);  // saved r10..r13 and pr
    if (load<uint8_t>(player + 204) == 1) return 0;
    if (load<uint8_t>(player + 205) == 0) return 0;
    uint32_t code = 85;
    uint32_t argument;
    if (load<uint8_t>(player + 205) == 1) {
        code = 125;
        argument = load<uint32_t>(record + 40);
    } else {
        if (load<uint8_t>(player + 205) == 4) code = 90;
        const int32_t index = load<int8_t>(record + 12);
        argument = load<uint32_t>(load<uint32_t>(context.address + 40) + 408 + 4 * static_cast<uint32_t>(index));
    }
    call_game<void>(kEnterStateFunction, player, record, argument, code);
    store<uint8_t>(player + 204, 1);
    return 1;
}

// Needs the record's first byte to be 4, 5 or 6 and the player's byte +0xC7 to be one of 74..76, 113, 114. When the
// byte +0x11 of the context's +4 record's entry is 49 it also asks the zone scan (with 2.5 and 1.5) and returns 0 if
// that reports 1. Returns 1 when it gets through; failing the early tests gives 0.
uint32_t chase_allowed(uint32_t player, uint32_t other, uint32_t record, ContextPointer context) {
    GuestFrame frame(8);  // saved pr, one local
    constexpr float kFar = 2.5f;
    constexpr float kNear = 1.5f;
    switch (load<uint8_t>(record)) {
        case 4: case 5: case 6: break;
        default: return 0;
    }
    switch (Player(player).byte_0xc7()) {
        case 74: case 75: case 76: case 113: case 114: break;
        default: return 0;
    }
    const uint32_t table = load<uint32_t>(load<uint32_t>(context.address + 4) + 15496);
    if (load<uint8_t>(table + kObjectTypeOffset) == 49) {
        if (call_game<int32_t>(kScanZoneFunction, other, other, record, kFar, kNear) == 1) return 0;
    }
    return 1;
}

// When the context's first byte is not 2 and the type byte of `other` is 6, 7, 8 or 10, sets the flag byte at +0x80
// of `player`. Unless the type is 6, it then sets +0x64 of the record `owner` points to (+0xD00), except when
// player+0x53 and that record's +0x3C4 hold the same value 3 or 4.
void mark_contact(uint32_t player, uint32_t owner, uint32_t other, ContextPointer context) {
    const uint32_t teamRecord = Player(owner).team();
    if (load<int8_t>(load<uint32_t>(context.address + 4)) == 2) return;
    const uint32_t type = load<uint8_t>(other + kObjectTypeOffset);
    if (type != 6 && type != 7 && type != 8 && type != 10) return;
    store<uint8_t>(player + 128, 1);
    if (load<uint8_t>(other + kObjectTypeOffset) == 6) return;
    const uint8_t mine = load<uint8_t>(player + 83);
    const uint8_t theirs = load<uint8_t>(teamRecord + 964);
    if (mine == 4 && theirs == 4) return;
    if (mine == 3 && theirs == 3) return;
    store<uint8_t>(teamRecord + 100, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0688BC, ai_type_priority, game::player::type_priority)
VS2_GAME_FUNCTION(0x0C07BD98, ai_pair_midpoint, game::player::pair_midpoint)
VS2_GAME_FUNCTION(0x0C07BCC0, ai_pair_midpoint3, game::player::pair_midpoint3)
VS2_GAME_FUNCTION(0x0C0702D4, ai_release_mode_flag, game::player::set_mode_flag)
VS2_GAME_FUNCTION(0x0C0684F8, player_slot_from_id, game::player::slot_from_id)
VS2_GAME_FUNCTION(0x0C0682A0, ai_time_left_for_entry, game::player::time_left)
VS2_GAME_FUNCTION(0x0C0686AE, ai_steps_until_entry, game::player::steps_until_entry)
VS2_GAME_FUNCTION(0x0C068958, ai_copy_context_point, game::player::store_context_pair)
VS2_GAME_FUNCTION(0x0C05D1B2, ai_classify_by_type, game::player::classify_by_type)
VS2_GAME_FUNCTION(0x0C060F44, ai_start_state_once, game::player::start_state_once)
VS2_GAME_FUNCTION(0x0C05BC54, ai_chase_allowed, game::player::chase_allowed)
VS2_GAME_FUNCTION(0x0C062812, ai_mark_contact, game::player::mark_contact)
