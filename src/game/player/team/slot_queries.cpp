// Small queries and updates on the slot records the player code reaches through the caller's context object (r14):
// the role/flag lookups, the AI pair-distance helpers and the ball field tests. Offsets are written out; where the
// original's meaning is not established the names stay neutral.
#include <cmath>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// The float with the given bit pattern (the game's constants are not always the nearest decimal literal).
float game_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

constexpr uint32_t kContextWorld = 4;        // pointer to the world record
constexpr uint32_t kContextSlotBase = 12;    // pointer to the base of 36-byte slot records (first at +36)
constexpr uint32_t kContextCurrent = 52;     // pointer to the current record; its half-word at +16 is a state code
constexpr uint32_t kContextPlayerArray = 196;  // inline array of player record pointers
constexpr uint32_t kContextSlotPair = 76;    // inline array of record pointers (two used here)
constexpr uint32_t kSlotRecordStride = 36;
constexpr uint32_t kSlotRecordFirst = 36;
constexpr uint32_t kSlotFlagsOffset = 28;
constexpr uint32_t kWorldBall = 14488;       // pointer to the ball record
constexpr uint32_t kWorldOwner = 14504;      // word whose low byte is a player index (-2: none)
constexpr uint32_t kWorldFlag = 14532;       // byte flag
constexpr uint32_t kPlayerIndexBase = 776;   // position of a player's own copy of its slot index in the array

// Address of slot record `index` (36-byte records after a 36-byte header).
uint32_t slot_record(uint32_t index, ContextPointer context) {
    return load<uint32_t>(context.address + kContextSlotBase) + kSlotRecordFirst + index * kSlotRecordStride;
}

}  // namespace

// Returns 2 when the context's current record is in state 2 and `value` is positive, else 0.
int32_t state_two_flag(int32_t value, ContextPointer context) {
    if (value > 0) {
        const uint32_t current = load<uint32_t>(context.address + kContextCurrent);
        if (load<int16_t>(current + 16) == 2) return 2;
    }
    return 0;
}

// Bit 6 (0x40) of the slot's flag word.
uint32_t slot_flag_bit6(uint32_t index, ContextPointer context) {
    return load<uint32_t>(slot_record(index, context) + kSlotFlagsOffset) & 0x40;
}

// Bit 8 (0x100) of the slot's flag word.
uint32_t slot_flag_bit8(uint32_t index, ContextPointer context) {
    return load<uint32_t>(slot_record(index, context) + kSlotFlagsOffset) & 0x100;
}

// Signed role byte of slot `index` (low 8 bits). For the current record's state codes 13 (when the byte at +208 of
// the context's +28 record is at least 10), 15 and 21 it is the byte at +16 of the 44-byte-strided record at
// context+196; for every other state it is the byte at +8 of the slot record.
int32_t slot_role_byte(uint32_t index, ContextPointer context) {
    constexpr uint32_t kRoleStride = 11 * 4;
    constexpr int16_t kStateA = 13, kStateB = 15, kStateC = 21;
    constexpr uint32_t kGateOffset = 208;
    constexpr uint32_t kGateLimit = 10;
    const int32_t state = load<int16_t>(load<uint32_t>(context.address + kContextCurrent) + 16);
    bool by_player = false;
    if (state == kStateA && load<uint8_t>(load<uint32_t>(context.address + 28) + kGateOffset) >= kGateLimit) {
        by_player = true;
    } else if (state == kStateB || state == kStateC) {
        by_player = true;
    }
    const uint32_t slot = index & 0xFF;
    if (by_player) {
        const uint32_t player = load<uint32_t>(context.address + kContextPlayerArray + slot * kRoleStride);
        return load<int8_t>(player + 16);
    }
    return load<int8_t>(slot_record(slot, context) + 8);
}

// Stores the value of the slot-state helper (0 or 2) into the word at +28 of `record`.
void set_slot_state_word(uint32_t record, int32_t value, ContextPointer /*context*/) {
    constexpr uint32_t kStateWordFunction = 0x0C09C7A0;
    GuestFrame frame(16);   // r8, pr and two locals
    const uint32_t result = call_game<uint32_t>(kStateWordFunction, value);
    store<uint32_t>(record + 28, result & 0xFF);
}

// Index 0..3 of the first of three descending thresholds (33.37, 26.25, 13.125 times the record's float at +76) that
// `value` exceeds and whose selected byte (+60 when it is exceeded, +61 otherwise) is 3; 3 when none match.
int32_t threshold_tier(uint32_t holder, float value, ContextPointer context) {
    const uint32_t first = load<uint32_t>(holder);
    const uint32_t record = load<uint32_t>(context.address + kContextSlotPair + 4 * static_cast<uint32_t>(
        static_cast<int32_t>(load<int8_t>(first + 14))));
    const uint32_t scales[3] = {0x42057AE1, 0x41D20000, 0x41520000};
    for (int32_t tier = 0; tier < 3; ++tier) {
        const float limit = load<float>(record + 76) * game_float(scales[tier]);
        const int32_t code = value > limit ? load<int8_t>(record + 60) : load<int8_t>(record + 61);
        if (code == 3) return tier;
    }
    return 3;
}

// Classifies the ball record's float at +8 against +-47.06 when its float at +16 is within 9.1 of zero:
// 1 beyond +47.06, 0 beyond -47.06 and -2 otherwise.
int32_t ball_end_zone(ContextPointer context) {
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float along = load<float>(ball + 8);
    const float across = std::fabs(load<float>(ball + 16));
    if (game_float(0x41119999) > across) {
        if (along > game_float(0x423C3D70)) return 1;
        if (game_float(0xC23C3D70) > along) return 0;
    }
    return -2;
}

// Clears the byte at +80, and for a record whose byte at +12 is below 25 and whose word at +24 has bit 2 set sets the
// half-words at +78 to 8 and at +76 to the one at +72.
void reset_slot_timer(uint32_t record) {
    store<int8_t>(record + 80, -1);
    if (load<int8_t>(record + 12) >= 25) return;
    if ((load<uint32_t>(record + 24) & 4) != 4) return;
    store<uint8_t>(record + 80, 0);
    store<uint16_t>(record + 78, 8);
    store<uint16_t>(record + 76, load<uint16_t>(record + 72));
}

// Fills the byte at +1 and the word at +4 of `out` from the ball record when the world's owner (-2: none) is a
// player whose descriptor byte equals out[0] and whose entry type (byte +19) is 1, 2 or 3; zero for type 4 or a
// mismatching owner, untouched for every other case.
void load_owner_status(uint32_t out, ContextPointer context) {
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    if (load<int8_t>(world + kWorldFlag) == 0) return;
    if (load<int8_t>(world) == 2) return;
    const uint32_t owner = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldOwner);
    const int32_t owner_index = static_cast<int8_t>(owner);
    if (owner_index == -2) return;
    const uint32_t player = load<uint32_t>(context.address + kContextPlayerArray +
                                           static_cast<uint32_t>(owner_index) * 4);
    bool clear = false;
    if (static_cast<uint32_t>(load<int8_t>(player + 14)) != load<uint8_t>(out)) {
        clear = true;
    } else {
        const uint32_t entry = load<uint32_t>(load<uint32_t>(player + 3328) + 628);
        const uint8_t type = load<uint8_t>(entry + 19);
        if (type == 1 || type == 2 || type == 3) {
            store<uint8_t>(out + 1, load<uint8_t>(entry + 19));
            const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
            store<uint32_t>(out + 4, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ball + 6))));
            return;
        }
        if (type != 4) return;
        clear = true;
    }
    if (clear) {
        store<uint8_t>(out + 1, 0);
        store<uint32_t>(out + 4, 0);
    }
}

// Writes into out+208 the distance between the two players the context's pair of records selects (their positions
// at +1136 / +1144), or 0 when the squared distance is not above a tiny threshold.
void pair_distance_to_record(uint32_t out, ContextPointer context) {
    const uint32_t first = load<uint32_t>(load<uint32_t>(context.address + kContextSlotPair) + kPlayerIndexBase);
    const uint32_t second = load<uint32_t>(load<uint32_t>(context.address + kContextSlotPair + 4) + kPlayerIndexBase);
    const uint32_t a = load<uint32_t>(context.address + kContextPlayerArray + first * 4);
    const uint32_t b = load<uint32_t>(context.address + kContextPlayerArray + second * 4);
    const float dx = load<float>(a + 1136) - load<float>(b + 1136);
    const float dz = load<float>(a + 1144) - load<float>(b + 1144);
    float sum = dz * dz;
    sum = dx * dx + sum;
    float distance = 0.0f;
    if (!(game_float(0x33D6BF94) > sum)) distance = std::sqrt(sum);
    store<float>(out + 208, distance);
}

// Sets the two flag bytes at +556 and +101 of the world record `record+4` points to from the float at +544 and the
// byte at +208 (0..), and the byte at +15 of `record` to 0 or 2 in the second case.
void update_airborne_flags(uint32_t record) {
    const uint32_t body = load<uint32_t>(record + 4);
    const float height = load<float>(body + 544);
    const uint32_t level = load<uint8_t>(body + 208);
    bool low = false;
    if (game_float(0x3ECCCCCC) > height) {
        low = true;
    } else if (!(level > 2) && game_float(0x3F666666) > height) {
        low = true;
    } else if (!(level > 1) && 2.0f > height) {
        low = true;
    }
    if (low) {
        store<uint8_t>(body + 556, 1);
        store<uint8_t>(body + 101, 0);
        return;
    }
    store<uint8_t>(body + 556, 0);
    store<uint8_t>(body + 101, 1);
    store<uint8_t>(record + 15, game_float(0x3F000000) > load<float>(body + 544) ? 0 : 2);
}

// Records the pair index of a player pair (+88 and its complement bit at +104), the word at +4 and a selection at +80
// taken from the pair's own slot (+8 + 4*index) or, when the pair test fails, from the context's slot table.
void set_pair_index(uint32_t pair, uint32_t value, uint32_t index, uint32_t argument, ContextPointer context) {
    constexpr uint32_t kPairTestFunction = 0x0C096AA2;
    GuestFrame frame(20);   // r11-r13, pr and one local
    store<uint32_t>(pair + 4, value);
    store<uint32_t>(pair + 88, index);
    store<uint32_t>(pair + 104, (index + 1) & 1);
    const uint32_t found = call_game<uint32_t>(kPairTestFunction, pair, index, argument, argument);
    uint32_t chosen;
    if (found == 0) {
        const uint32_t slot = load<uint32_t>(context.address + kContextSlotPair + index * 4);
        chosen = load<uint32_t>(slot + kPlayerIndexBase);
    } else {
        chosen = load<uint32_t>(pair + 8 + index * 4);
    }
    store<uint32_t>(pair + 80, chosen);
    if (static_cast<int32_t>(load<uint32_t>(pair + 16 + index * 4)) != -2) {
        store<uint32_t>(pair + 80, load<uint32_t>(pair + 16 + index * 4));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09C7A0, player_state_two_flag, game::player::state_two_flag)
VS2_GAME_FUNCTION(0x0C0ABB74, player_get_flag_bit6, game::player::slot_flag_bit6)
VS2_GAME_FUNCTION(0x0C0ABB5C, player_get_flag_bit8, game::player::slot_flag_bit8)
VS2_GAME_FUNCTION(0x0C0952CC, player_slot_role_byte, game::player::slot_role_byte)
VS2_GAME_FUNCTION(0x0C09C6DE, player_set_slot_state_word, game::player::set_slot_state_word)
VS2_GAME_FUNCTION(0x0C0A236E, ai_threshold_tier, game::player::threshold_tier)
VS2_GAME_FUNCTION(0x0C094F0A, ball_end_zone_code, game::player::ball_end_zone)
VS2_GAME_FUNCTION(0x0C0AA7BC, player_reset_slot_timer, game::player::reset_slot_timer)
VS2_GAME_FUNCTION(0x0C07EFD4, ai_load_owner_status, game::player::load_owner_status)
VS2_GAME_FUNCTION(0x0C096240, ai_pair_distance_to_record, game::player::pair_distance_to_record)
VS2_GAME_FUNCTION(0x0C09CEC8, player_update_airborne_flags, game::player::update_airborne_flags)
VS2_GAME_FUNCTION(0x0C096A16, ai_set_pair_index, game::player::set_pair_index)
