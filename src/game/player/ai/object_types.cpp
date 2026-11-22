// Classifiers of object types and ids: type priority, type class, slot of a player object id, and the chase and contact
// checks that depend on the type byte.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/ai/entry_refs.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kObjectTypeOffset = 0x11;  // byte in the record a player points to: object type code

constexpr uint32_t kScanZoneFunction = refs::kScanZone;

}  // namespace

// Priority 1..3 for a (type id, side) pair: 2 for a fixed set of ids, 3 for id 10, and for the 318..325 range it
// depends on the side argument. Anything else is 1.
int32_t type_priority(uint32_t /*unused*/, uint32_t typeRecord, uint32_t side) {
    const uint32_t type = load<uint32_t>(typeRecord);
    const uint32_t flag = side & 0xFF;
    switch (type) {
        case 4:
        case 5:
        case 8:
        case 9:
        case 42:
        case 43:
        case 11:
        case 455: return 2;
        case 10: return 3;
        case 318:
        case 319:
        case 320:
        case 321: return (flag == 0 || flag == 1) ? 2 : 1;
        case 322:
        case 323:
        case 324:
        case 325: return flag == 1 ? 2 : 1;
        default: return 1;
    }
}

// Classifies `record` by its type byte: 1 for types 1, 24, 26 (and 23/9, or 17, when the range check of `second`
// passes), 2 for types 2, 3, 13, 14, else 0. Type 17 additionally needs the record's word to lie in 332..334.
int32_t classify_by_type(uint32_t record, uint32_t second) {
    GuestFrame frame(20);  // saved pr, four locals
    const uint32_t type = load<uint8_t>(load<uint32_t>(record) + kObjectTypeOffset);
    switch (type) {
        case 1:
        case 24:
        case 26: return 1;
        case 23:
        case 9: return call_game<uint32_t>(kRangeFlagFunction, second, second) != 0 ? 1 : 0;
        case 17: {
            const int32_t value = load<int32_t>(load<uint32_t>(record));
            if (value < 332 || value > 334) return 0;
            return call_game<uint32_t>(kRangeFlagFunction, second, second) != 0 ? 1 : 0;
        }
        case 2:
        case 13:
        case 14:
        case 3: return 2;
        default: return 0;
    }
}

// Slot index 0..37 of a player object id in 508..544 (ids 520..524 and everything outside the range have none: 0).
int32_t slot_from_id(uint32_t id) {
    static constexpr uint8_t kSlots[37] = {6,  7,  11, 12, 13, 14, 15, 16, 17, 5,  1,  4,  0,  0,  0,  0,  0,  18, 19,
                                           20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37};
    const uint32_t index = id - 508;
    return index < 37 ? kSlots[index] : 0;
}

// Needs the record's first byte to be 4, 5 or 6 and the player's byte +0xC7 to be one of 74..76, 113, 114. When the
// byte +0x11 of the context's +4 record's entry is 49 it also asks the zone scan (with 2.5 and 1.5) and returns 0 if
// that reports 1. Returns 1 when it gets through; failing the early tests gives 0.
uint32_t chase_allowed(uint32_t player, uint32_t other, uint32_t record, ContextPointer context) {
    GuestFrame frame(8);  // saved pr, one local
    constexpr float kFar = 2.5f;
    constexpr float kNear = 1.5f;
    switch (load<uint8_t>(record)) {
        case 4:
        case 5:
        case 6: break;
        default: return 0;
    }
    switch (Player(player).byte_0xc7()) {
        case 74:
        case 75:
        case 76:
        case 113:
        case 114: break;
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
VS2_GAME_FUNCTION(0x0C05D1B2, ai_classify_by_type, game::player::classify_by_type)
VS2_GAME_FUNCTION(0x0C0684F8, player_slot_from_id, game::player::slot_from_id)
VS2_GAME_FUNCTION(0x0C05BC54, ai_chase_allowed, game::player::chase_allowed)
VS2_GAME_FUNCTION(0x0C062812, ai_mark_contact, game::player::mark_contact)
