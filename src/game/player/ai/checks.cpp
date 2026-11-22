// AI predicates and per-player update steps that read the caller's "current object" (r14) or call other game
// functions. Fields of the context record are named by offset: what it is has not been established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRadiusTable = 0x0C12BAEC;            // rows of three floats per slot
constexpr uint32_t kSlotFromIdFunction = 0x0C0684F8;      // player_slot_from_id
constexpr uint32_t kMapCellLookupFunction = 0x0C0E16AA;   // map_cell_lookup_value
constexpr uint32_t kFormationStepFunction = 0x0C069B70;   // ai_formation_step
constexpr uint32_t kInitTailFunction = 0x0C0692C0;
constexpr uint32_t kMidpointFunction = 0x0C07BD98;        // pair_midpoint (ai/helpers.cpp)
constexpr uint32_t kObjectTypeOffset = 0x11;

constexpr uint32_t kIdOffset = 0x44;       // u16 id of the player's entry in the context's table (+0x38)
constexpr uint32_t kTimeOffset = 0x4A0;    // float: current time / progress (1184)

}  // namespace

// Fills radii[0] (always) and radii[1] (side dependent) from the table row of the player's slot; returns 1 when the
// player's float at +0x4A0 lies between them (inclusive), else 0. The row index comes from the id at +0x44.
int32_t collision_radii(uint32_t player, uint32_t outFirst, uint32_t outSecond) {
    GuestFrame frame(24);  // saved r12, r13, fr15 and pr, two locals
    const uint32_t team = Player(player).team();
    const float value = Player(player).float_0x4a0();
    const uint32_t id = static_cast<uint32_t>(load<int16_t>(player + kIdOffset));
    const uint32_t slot = call_game<uint32_t>(kSlotFromIdFunction, id) & 0xFF;
    const uint32_t row = kRadiusTable + slot * 12;
    store<float>(outFirst, load<float>(row));
    const uint32_t offset = load<uint8_t>(team + 761) == 0 ? 8 : 4;
    store<float>(outSecond, load<float>(row + offset));
    if (load<float>(outFirst) > value) return 0;
    if (value > load<float>(outSecond)) return 0;
    return 1;
}

// Sets up a player record from the entry the source record's id (+0x44) selects in the context's table (+0x38):
// stores the entry, its type-indexed table address, and the entry's type and subtype bytes, then initialises the
// sub-record at +0x148. The tail call's result is not used by the callers seen.
void init_from_entry(uint32_t player, uint32_t source, ContextPointer context) {
    constexpr uint32_t kTypeTable = 0x0C12BF10;  // words indexed by the entry's type byte
    const int32_t id = load<int16_t>(source + kIdOffset);
    const uint32_t table = load<uint32_t>(context.address + 56);
    const uint32_t entry = load<uint32_t>(table + 4 * static_cast<uint32_t>(id));
    store<uint32_t>(player, entry);
    store<uint32_t>(player + 8, kTypeTable + 4 * load<uint8_t>(entry + kObjectTypeOffset));
    store<uint16_t>(player + 144, 0);
    store<uint32_t>(player + 4, load<uint32_t>(load<uint32_t>(context.address + 56)));
    store<int8_t>(player + 138, load<int8_t>(load<uint32_t>(player) + kObjectTypeOffset));
    store<int8_t>(player + 137, load<int8_t>(load<uint32_t>(player) + 16));
    tail_call_game<void>(kInitTailFunction, player + 328);
}

// Code 0..3 from a chain of tests on a player and a second one; meaning of the individual tests is not established.
// 1 is returned as soon as the context's +8 record has something other than -2 in its +0x3C word. 3 and 2 come from
// the last two tests on the context's +4 records (a float at +0x14 of the +0x3898 record against 11.11, and an entry
// of type 17 whose id matches the +0x50 word of the +8 record). 0 for everything else.
int32_t situation_code(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr float kLimit = 8.0f;
    constexpr float kThresholdFloat = 0x1.638e36p+3f;  // game value 11.1111097
    const uint32_t team = Player(other).team();
    if (load<float>(team + 148) > kLimit) return 0;
    const uint8_t phase = load<uint8_t>(player + 197);
    if (phase != 0 && phase != 4) return 0;
    const uint8_t kind = load<uint8_t>(player + 137);
    if (kind != 1 && kind != 2) return 0;
    const uint32_t record = load<uint32_t>(context.address + 8);
    if (load<int32_t>(record + 60) != -2) return 1;
    if (load<int32_t>(load<uint32_t>(context.address + 8) + 80) == -2) return 0;
    const uint32_t world = load<uint32_t>(context.address + 4);
    const uint32_t otherId = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(other + 14)));
    if (load<uint32_t>(world + 14516) == otherId) return 0;
    const uint32_t entry = load<uint32_t>(world + 15496);
    if (load<uint8_t>(entry + 19) == 1) {
        const uint32_t speedRecord = load<uint32_t>(world + 14488);
        if (!(kThresholdFloat > load<float>(speedRecord + 20))) return 3;
    }
    if (load<uint8_t>(entry + kObjectTypeOffset) != 17) return 0;
    const uint32_t pending = load<uint32_t>(load<uint32_t>(context.address + 8) + 80);
    if (pending != load<uint32_t>(load<uint32_t>(context.address + 4) + 14504)) return 0;
    if (load<int32_t>(load<uint32_t>(context.address + 4) + 4) > 40) return 0;
    return 2;
}

// Whether `player` may take part with a candidate of a given kind. `mode` of 0 always allows; the candidate's byte
// at +0x18 (0..2) chooses the rule, mostly on the player's byte at +0x75 (0 or 1 allow, larger values forbid).
int32_t action_allowed(uint32_t player, uint32_t owner, uint32_t candidate, uint32_t mode) {
    if (mode == 0) return 1;
    const uint32_t player117 = load<uint8_t>(player + 117);
    switch (load<uint8_t>(candidate + 24)) {
        case 2: {
            const uint32_t state = load<uint8_t>(Player(owner).team() + 208);
            if (state == 0 || state == 1 || state == 2) return 1;
            return player117 > 1 ? 0 : 1;
        }
        case 1: {
            const uint32_t type = load<uint8_t>(candidate + kObjectTypeOffset);
            if (type == 79) return 1;
            if (type == 15) {
                if (player117 == 1) return 1;
                if (player117 != 0) return 0;
                return mode == 2 ? 1 : 0;
            }
            if (type == 17) return player117 == 1 ? 1 : 0;
            if (type == 57) {
                const uint32_t word = load<uint32_t>(candidate);
                if (word == 84 || word == 85 || word == 86) return player117 == 1 ? 1 : 0;
            }
            return player117 > 1 ? 0 : 1;
        }
        default:
            return 1;
    }
}

// Remaining distance to the zone limit for a type-23 object: stores -1.0 to `out` first; then the limit for the
// player's id (a fixed table of floats 10..26 for ids 33..41 and 370..375, in game units) is compared with the
// player's float at +0x4A0. Writes now-limit when the limit is still ahead and returns 0; writes 0 and returns 1
// when it has been reached. Not a type-23 object, or an id without a limit: returns 0 with -1 stored.
int32_t zone_limit_reached(uint32_t player, uint32_t out, ContextPointer context) {
    const uint32_t id = load<uint16_t>(player + kIdOffset);
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + 56) + 4 * id);
    const float now = load<float>(player + kTimeOffset);
    store<float>(out, -1.0f);
    if (load<uint8_t>(entry + kObjectTypeOffset) != 23) return 0;
    float limit;
    switch (id) {
        case 33: limit = 10.0f; break;
        case 35: limit = 12.0f; break;
        case 36: limit = 15.0f; break;
        case 37: limit = 12.0f; break;
        case 38: limit = 14.0f; break;
        case 39: limit = 12.0f; break;
        case 40: limit = 19.0f; break;
        case 41: limit = 21.0f; break;
        case 370: limit = 18.0f; break;
        case 371: limit = 22.0f; break;
        case 372: limit = 23.0f; break;
        case 373: limit = 23.0f; break;
        case 374: limit = 20.0f; break;
        case 375: limit = 26.0f; break;
        default: return 0;
    }
    if (limit > now) {
        store<float>(out, now - limit);
        return 0;
    }
    store<float>(out, 0.0f);
    return 1;
}

// Resets a player's action flags and runs a formation step. Flags at +0xC4 and +0x2A are cleared; the byte pair at
// +0x2B/+0x2C toggles (+0x2B -> 0, +0x2C -> 1 when +0x2B was 1; otherwise +0x2C is cleared if it was 1). After the
// formation step the target heading (+0x34) becomes the other record's +0x2C offset by the player's own +0xAC and
// the signed amount at descriptor+0x54 (negated when bit 1 of the other record's +0x18 is set), as a 16-bit
// angle; the same value is stored at +0x7C of the other record's team record.
void start_formation_step(uint32_t player, uint32_t other) {
    GuestFrame frame(12);  // saved r12, r13 and pr
    store<uint8_t>(player + 196, 0);
    store<uint8_t>(player + 42, 0);
    if (load<int8_t>(player + 43) == 1) {
        store<uint8_t>(player + 43, 0);
        store<uint8_t>(player + 44, 1);
    } else if (load<int8_t>(player + 44) == 1) {
        store<uint8_t>(player + 44, 0);
    }
    const uint32_t bit = (load<uint32_t>(other + 24) >> 1) & 1;
    call_game<void>(kFormationStepFunction, player, other, static_cast<int32_t>(load<int16_t>(other + 68)), bit,
                    load<float>(other + 1192));
    // Re-read after the call: the step may change these.
    const uint32_t flags = load<uint32_t>(other + 24);
    const uint32_t base = load<uint32_t>(other + 44);
    const uint32_t amount = load<uint32_t>(load<uint32_t>(player) + 84);
    const uint32_t signedAmount = (((flags >> 1) & 1) != 0) ? 0u - amount : amount;
    uint32_t heading = (base + signedAmount) & 0xFFFF;
    heading = (heading + static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + 172)))) & 0xFFFF;
    store<uint32_t>(player + 52, heading);
    store<uint32_t>(Player(other).team() + 124, heading);
}

// Writes two bytes to `out`. When the byte at +0x22C of the entry's record (found through the context's table at
// +0x54, indexed by the other player's signed byte at +0x0E) is 1: out[0] = 0, out[1] = 1. Otherwise out[1] is 1 when
// the entry's byte at +0x10 is non-zero, and out[0] is the map cell value at a signed 16-bit coordinate: the record's
// field at +0x84 minus the other player's word at +0x2C (entry word +0x24 clear and the player's byte at +0x8A is 75
// or 76), else the record's field at +0x21C minus its field at +0xCC.
void zone_cell_pair(uint32_t player, uint32_t other, uint32_t out, ContextPointer context) {
    GuestFrame frame(12);  // saved r12, r13 and pr
    const int32_t index = load<int8_t>(other + 14);
    const uint32_t entry = load<uint32_t>(context.address + 84 + 4 * static_cast<uint32_t>(index));
    const uint32_t record = load<uint32_t>(entry + 4);
    if (load<int8_t>(record + 556) == 1) {
        store<uint8_t>(out + 1, 1);
        store<uint8_t>(out, 0);
        return;
    }
    int32_t difference;
    const uint8_t code = load<uint8_t>(player + 138);
    if (load<uint32_t>(entry + 36) == 0 && (code == 75 || code == 76)) {
        const int32_t first = load<int16_t>(record + 132);
        difference = first - static_cast<int32_t>(load<uint32_t>(other + 44));
    } else {
        const int32_t first = load<int16_t>(record + 540);
        difference = first - load<int16_t>(record + 204);
    }
    difference = static_cast<int16_t>(difference);
    const uint8_t flag = load<int8_t>(entry + 16) == 0 ? 0 : 1;
    store<uint8_t>(out + 1, flag);
    const uint32_t cell = call_game<uint32_t>(kMapCellLookupFunction, static_cast<uint32_t>(difference));
    store<uint8_t>(out, static_cast<uint8_t>(cell));
}

// Fills a table of 17 midpoints: for each slot i, the pair-midpoint lookup against the two players at +8 and +12
// writes (x, z) to +0x2FC + 8*i and +0x388 + 8*i; when the lookup
// finds nothing the x value is set to 1000.0. Finally copies the two player words +0 and +4 to +0x2F8 and +0x384.
void collect_pair_midpoints(uint32_t player) {
    GuestFrame frame(32);  // saved r8..r13, fr15 and pr
    constexpr float kNone = 1000.0f;
    constexpr uint32_t kFirstBase = 760;
    constexpr uint32_t kSecondBase = kFirstBase + 144;
    for (uint32_t i = 0; i < 17; ++i) {
        const uint32_t first = player + kFirstBase + 4 + 8 * i;
        if (call_game<int32_t>(kMidpointFunction, load<uint32_t>(player + 8), i, first, first + 4) == 0) {
            store<float>(first, kNone);
        }
        const uint32_t second = player + kSecondBase + 8 * i;
        if (call_game<int32_t>(kMidpointFunction, load<uint32_t>(player + 12), i, second, second + 4) == 0) {
            store<float>(second, kNone);
        }
    }
    store<uint32_t>(player + 760, load<uint32_t>(player));
    store<uint32_t>(player + 900, load<uint32_t>(player + 4));
}

// Reads back a midpoint collected above: `key` selects the first table when it equals both the record's +0 word and
// the copy at +0x2F8, else the second table when it equals both +4 and the copy at +0x384. The (x, z) entry for
// `pair` is written to `outX` and to the fifth (stack) argument and 1 is returned; 0 when no table matches or the
// entry holds the 1000.0 "none" mark.
int32_t cached_pair_midpoint(uint32_t record, uint32_t key, uint32_t pair, uint32_t outX) {
    constexpr float kNone = 1000.0f;
    constexpr uint32_t kFirstKey = 0, kFirstCopy = 760, kFirstTable = 764;
    constexpr uint32_t kSecondKey = 4, kSecondCopy = 900, kSecondTable = 904;
    const uint32_t outZ = stack_argument(0);
    uint32_t table;
    if (load<uint32_t>(record + kFirstKey) == key && load<uint32_t>(record + kFirstCopy) == key) {
        table = kFirstTable;
    } else if (load<uint32_t>(record + kSecondKey) == key && load<uint32_t>(record + kSecondCopy) == key) {
        table = kSecondTable;
    } else {
        return 0;
    }
    const uint32_t entry = record + table + 8 * pair;
    if (load<float>(entry) == kNone) return 0;
    store<float>(outX, load<float>(entry));
    store<float>(outZ, load<float>(entry + 4));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06553A, player_get_collision_radii, game::player::collision_radii)
VS2_GAME_FUNCTION(0x0C06B43E, player_init_from_entity, game::player::init_from_entry)
VS2_GAME_FUNCTION(0x0C06459A, ai_situation_code, game::player::situation_code)
VS2_GAME_FUNCTION(0x0C061600, ai_action_allowed, game::player::action_allowed)
VS2_GAME_FUNCTION(0x0C06811C, ai_zone_limit_reached, game::player::zone_limit_reached)
VS2_GAME_FUNCTION(0x0C06A8F2, ai_start_formation_step, game::player::start_formation_step)
VS2_GAME_FUNCTION(0x0C0625C2, ai_zone_cell_pair, game::player::zone_cell_pair)
VS2_GAME_FUNCTION(0x0C07AAB2, ai_collect_pair_midpoints, game::player::collect_pair_midpoints)
VS2_GAME_FUNCTION(0x0C07AA60, ai_cached_pair_midpoint, game::player::cached_pair_midpoint)
