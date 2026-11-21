// Small helpers that reset or copy parts of a player's state block, and classify player ids.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDescriptorTypeOffset = 0x13;  // byte in the descriptor record the player points to
constexpr uint8_t kDescriptorTypeSpecial = 4;

constexpr uint32_t kFlagGate = 0xD0;     // byte: the flag at +0x85 is only cleared while this is set
constexpr uint32_t kFlag85 = 0x85;       // byte flag
constexpr uint32_t kFlag83 = 0x83;       // byte flags cleared together by the motion reset
constexpr uint32_t kFlag84 = 0x84;
constexpr uint32_t kFlagCB = 0xCB;
constexpr uint32_t kFlag28 = 0x28;
constexpr uint32_t kWord1C = 0x1C;
constexpr uint32_t kScaleA = 0x494;  // floats in the second record, reset to 1.0
constexpr uint32_t kScaleB = 0x498;

constexpr uint32_t kTeamPointer = 0xD00;           // pointer to the team record, inside the match record
constexpr uint32_t kTeamXThreshold = 0x84;         // s16 in the team record
constexpr uint32_t kPlayerWord34 = 0x34;           // player word whose low half is compared with it
constexpr uint32_t kPlayerSideWord = 0x2C;          // word of the first player compared by side_class
constexpr uint32_t kOtherSideWord = 0x28;
constexpr int32_t kSideClassSameLimit = 0x4FFF;    // |difference| at or beyond this means "other side"
constexpr int32_t kSideClassNear = 0x55;
constexpr int32_t kSideClassFar = 0x54;

// Distinct ids that classify_id maps to 1..14, in table order.
constexpr int32_t kClassifiedIds[] = {0x1FE, 0x1FF, 0x200, 0x201, 0x202, 0x203, 0x204,
                                      0x207, 0x21B, 0x21C, 0x21D, 0x21E, 0x21F, 0x220};

constexpr uint32_t kIdOffset = 0x44;       // u16
constexpr uint32_t kRangeValueOffset = 0x4A0;  // float
constexpr uint32_t kIdA = 0x2DA;
constexpr uint32_t kIdB = 0x2E0;
constexpr float kRangeALow = 14.0f, kRangeAHigh = 22.0f;
constexpr float kRangeBLow = 20.0f, kRangeBHigh = 27.0f;

constexpr float kLargeScale = 100000.0f;

}  // namespace

// Clears the flag at +0x85 while the gate byte (+0xD0) is set, unless the player's descriptor is of the special type.
void clear_flag_0x85(uint32_t player) {
    if (load<int8_t>(player + kFlagGate) == 0) return;
    const uint32_t descriptor = load<uint32_t>(player);
    if (load<uint8_t>(descriptor + kDescriptorTypeOffset) == kDescriptorTypeSpecial) return;
    store<uint8_t>(player + kFlag85, 0);
}

// Clears the player's motion flags and sets the two scale floats of its companion record back to 1.0.
// `other` is the second record (its use of +0x494/+0x498 is all that is known).
void reset_motion_state(uint32_t player, uint32_t other) {
    store<uint8_t>(player + kFlagCB, 0);
    store<uint8_t>(player + kFlag83, 0);
    store<uint8_t>(player + kFlag85, 0);
    store<uint8_t>(player + kFlag84, 0);
    store<uint8_t>(player + kFlag28, 0);
    store<float>(other + kScaleB, 1.0f);
    store<float>(other + kScaleA, 1.0f);
    store<uint32_t>(player + kWord1C, 0);
}

// -1 when the player's word at +0x34 (low 16 bits) is above the team's x threshold, else 1. `match` holds the pointer
// to the team record at +0xD00.
int32_t compare_x_side(uint32_t player, uint32_t match) {
    const uint32_t team = load<uint32_t>(match + kTeamPointer);
    const int32_t threshold = load<int16_t>(team + kTeamXThreshold);
    const int16_t difference = static_cast<int16_t>(threshold - load<int32_t>(player + kPlayerWord34));
    return difference >= 0 ? 1 : -1;
}

// 0x55 when the 16-bit distance between the players' words (+0x2C of the first, +0x28 of the second; meaning unknown)
// is below 0x4FFF
// in magnitude, else 0x54.
int32_t side_class(uint32_t player, uint32_t other) {
    const int32_t difference =
        static_cast<int16_t>(load<int32_t>(other + kOtherSideWord) - load<int32_t>(player + kPlayerSideWord));
    const int32_t magnitude = (difference >= 0 ? difference : -difference) & 0xFFFF;
    return magnitude >= kSideClassSameLimit ? kSideClassFar : kSideClassNear;
}

// Zeroes a 13-word block: a word at +0, a byte at +4, then words/floats from +8 to +0x30.
void clear_state_block(uint32_t block) {
    store<uint32_t>(block + 0x00, 0);
    store<uint8_t>(block + 0x04, 0);
    store<float>(block + 0x10, 0.0f);
    store<uint32_t>(block + 0x0C, 0);
    store<uint32_t>(block + 0x08, 0);
    store<uint32_t>(block + 0x14, 0);
    store<float>(block + 0x24, 0.0f);
    store<float>(block + 0x20, 0.0f);
    store<float>(block + 0x1C, 0.0f);
    store<float>(block + 0x18, 0.0f);
    store<float>(block + 0x2C, 0.0f);
    store<float>(block + 0x28, 0.0f);
    store<uint32_t>(block + 0x30, 0);
}

// Stores a 3-float vector at +0x1C.
void vec3_set_at_0x1c(uint32_t record, float x, float y, float z) {
    store<float>(record + 0x1C, x);
    store<float>(record + 0x20, y);
    store<float>(record + 0x24, z);
}

// Copies 3 words from `source` to +0x1C of the record, one word at a time.
void vec3_copy_to_0x1c(uint32_t record, uint32_t source) {
    store<uint32_t>(record + 0x1C, load<uint32_t>(source + 0));
    store<uint32_t>(record + 0x20, load<uint32_t>(source + 4));
    store<uint32_t>(record + 0x24, load<uint32_t>(source + 8));
}

// Initialises a pair: `first` at +0, a large number (100000) at +4, 1.0 at +8 and +0xC.
void init_scaled_pair(uint32_t pair, uint32_t first) {
    store<uint32_t>(pair, first);
    store<float>(pair + 4, kLargeScale);
    store<float>(pair + 12, 1.0f);
    store<float>(pair + 8, 1.0f);
}

// Initialises a record of two scaled pairs: `first` and `second` at +0 and +4, a cleared word at +8 and the low
// half of `tag` at +0xC, then the pairs at +0x10 and +0x20 through init_scaled_pair with the fifth and sixth
// (stack) arguments as their first words. The second pair is set up by a tail call.
void init_scaled_pair_record(uint32_t record, uint32_t first, uint32_t second, uint32_t tag) {
    constexpr uint32_t kInitScaledPair = 0x0C065838;  // init_scaled_pair above
    constexpr uint32_t kPairA = 0x10, kPairB = 0x20;
    store<uint32_t>(record, first);
    store<uint32_t>(record + 4, second);
    store<uint32_t>(record + 8, 0);
    store<uint16_t>(record + 0xC, static_cast<uint16_t>(tag));
    const uint32_t pairAFirst = stack_argument(0);
    {
        GuestFrame frame(8);  // saved register and the return address
        call_game<void>(kInitScaledPair, record + kPairA, pairAFirst);
    }
    tail_call_game<void>(kInitScaledPair, record + kPairB, stack_argument(1));
}

// Index 1..14 of a known id, 0 for any other id.
int32_t index_from_id(int32_t id) {
    for (int32_t i = 0; i < 14; ++i) {
        if (kClassifiedIds[i] == id) return i + 1;
    }
    return 0;
}

// True when a player with id 0x2DA (resp. 0x2E0) has its value at +0x4A0 within [14, 22] (resp. [20, 27]).
// Written as "not below the low bound and not above the high bound" so that NaN counts as inside.
bool special_id_in_range(uint32_t player) {
    const uint32_t id = load<uint16_t>(player + kIdOffset);
    const float value = load<float>(player + kRangeValueOffset);
    float low, high;
    if (id == kIdA) {
        low = kRangeALow, high = kRangeAHigh;
    } else if (id == kIdB) {
        low = kRangeBLow, high = kRangeBHigh;
    } else {
        return false;
    }
    if (low > value) return false;
    if (value > high) return false;
    return true;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C062890, player_clear_flag_0x85, game::player::clear_flag_0x85)
VS2_GAME_FUNCTION(0x0C063688, player_reset_motion_state, game::player::reset_motion_state)
VS2_GAME_FUNCTION(0x0C064578, ai_compare_x_side, game::player::compare_x_side)
VS2_GAME_FUNCTION(0x0C0655A4, player_side_class, game::player::side_class)
VS2_GAME_FUNCTION(0x0C0657DC, player_clear_state_block, game::player::clear_state_block)
VS2_GAME_FUNCTION(0x0C065812, vec3_set_at_0x1c, game::player::vec3_set_at_0x1c)
VS2_GAME_FUNCTION(0x0C065820, vec3_copy_to_0x1c, game::player::vec3_copy_to_0x1c)
VS2_GAME_FUNCTION(0x0C065838, player_init_scaled_pair, game::player::init_scaled_pair)
VS2_GAME_FUNCTION(0x0C06584E, player_init_scaled_pair_record, game::player::init_scaled_pair_record)
VS2_GAME_FUNCTION(0x0C0685E4, player_index_from_id, game::player::index_from_id)
VS2_GAME_FUNCTION(0x0C068FB0, player_special_id_in_range, game::player::special_id_in_range)
