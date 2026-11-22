// Player action codes: class and passivity of a code, the code of a direction angle, the target action code test and the
// ball action request.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
// Maps action code 5, 10, 11 to 1, 2, 3; every other code (4 included) to 0.
uint32_t action_class(uint32_t code) {
    switch (code) {
        case 5: return 1;
        case 10: return 2;
        case 11: return 3;
        default: return 0;
    }
}

// True for action codes 0, 4, 10 and 12.
bool action_is_passive(uint32_t code) { return code == 0 || code == 4 || code == 10 || code == 12; }

// Records an action request in the ball state: clears the word at +0x1DC and sets the one after it to 1, stores the
// three parameters and sets the flag byte at +0x16.
void set_action_request(uint32_t ball, uint32_t code, uint32_t param, uint32_t extra) {
    constexpr uint32_t kRequest = 0x1DC;
    store<uint32_t>(ball + kRequest, 0);
    store<uint32_t>(ball + kRequest + 4, 1);
    store<uint32_t>(ball + kRequest - 4, code);
    store<uint32_t>(ball + kRequest + 8, extra);
    store<uint32_t>(ball + kRequest + 12, param);
    store<uint32_t>(ball + kRequest + 16, param);
    store<uint8_t>(ball + 22, 1);
}

// True when the byte at +0x2FE of the record that +4 points to is at least 0x47 (71).
bool byte_0x2fe_at_least_71(uint32_t record) {
    constexpr uint32_t kThresholdByte = 0x2FE;
    constexpr uint32_t kThreshold = 71;
    const uint32_t target = load<uint32_t>(record + 4);
    return load<uint8_t>(target + kThresholdByte) >= kThreshold;
}

// An empty action: always reports 1.
int32_t always_one() { return 1; }

// The eight-way action code of a direction `angle` (a signed 16-bit-range value) for team entry `team`: the angle is
// rounded to the nearest eighth of a turn (half an eighth is added in the direction of the angle's sign) and the sector
// number is rotated by 2, or by 6 when the team's byte +48 is zero.
int32_t action_code_from_angle(uint32_t teamIndex, int32_t angle, ContextPointer context) {
    constexpr uint32_t kTeamMirrorByte = 48;
    constexpr uint32_t kHalfSector = 4096;
    constexpr uint32_t kSectorMask = 0xE000;  // three bits: eight sectors of 0x2000
    // Codes per sector for a team whose byte +48 is non-zero / zero.
    static constexpr int32_t kCodes[2][8] = {{2, 3, 4, 5, 6, 7, 0, 1}, {6, 7, 0, 1, 2, 3, 4, 5}};
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(teamIndex));
    const bool mirrored = load<int8_t>(team + kTeamMirrorByte) == 0;
    const uint32_t rounding = angle >= 0 ? kHalfSector : static_cast<uint32_t>(-static_cast<int32_t>(kHalfSector));
    const uint32_t sector = ((rounding + static_cast<uint32_t>(angle)) & kSectorMask) & 0xFFFF;
    return kCodes[mirrored ? 1 : 0][sector >> 13];
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B4344, player_action_class, game::player::action_class)
VS2_GAME_FUNCTION(0x0C0B46E4, player_action_is_passive, game::player::action_is_passive)
VS2_GAME_FUNCTION(0x0C0B5A5A, ball_set_action_request, game::player::set_action_request)
VS2_GAME_FUNCTION(0x0C09CB84, player_target_action_code_ge_71, game::player::byte_0x2fe_at_least_71)
VS2_GAME_FUNCTION(0x0C0DECCC, player_action_always_one, game::player::always_one)
VS2_GAME_FUNCTION(0x0C0B1DF8, player_action_code_from_angle, game::player::action_code_from_angle)
