// Whether player A can pass to / face player B: checks the headings between them, the pair table of the context and
// the two teams' flag bytes, and records a facing level on each team (byte +833). The context (r14) is a
// ContextPointer; its first word is the game's angle routine.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairGetField = refs::kPairGetField;   // obj_pair_get_field(table, key, mask): non-zero on a match

constexpr uint32_t kContextTable = 40;       // word: pair table
constexpr uint32_t kContextKinds = 56;       // word: table of kind records, indexed by the other's action code (s16 +68)

constexpr uint32_t kPlayerFlags = 24;        // word; bit 1 reverses the other's turn direction
constexpr uint32_t kPlayerId = 12;           // s8
constexpr uint32_t kPlayerHeadingGoal = 40;  // word: wanted heading (low 16 bits)
constexpr uint32_t kPlayerHeading = 44;      // word: current heading (low 16 bits)
constexpr uint32_t kPlayerCode = 68;         // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kKindTurn = 136;          // word: heading offset of the other's action
constexpr uint32_t kTeamMask = 119;          // s8: team flag byte
constexpr uint32_t kTeamLevel = 833;         // byte: written facing level

}  // namespace

// Returns 1 when player `first` may deal with player `second` (both pair-table lookups
// succeed within a window of 16383 on the heading, or the teams share a flag bit and the angle between them is
// small), else 0. As a side effect the facing level of each team is written: the first team's level (0, 1 or 3)
// and the second's (0, 2 or 3). When the pair-table path decides, or the teams share no flag bit, the original
// never sets the register it stores as the second team's level: that byte is whatever the caller had in r11.
int32_t check_facing(uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kPairMask = 0x19800;
    constexpr int32_t kWindow = 16383;
    constexpr int32_t kClose = 1456;
    constexpr int32_t kQuarter = 24575;
    constexpr int32_t kEighth = 8191;

    GuestFrame frame(52);  // six saved registers, the return address and six local words
    const uint32_t team_first = load<uint32_t>(first + Player::kTeamPointer);
    const uint32_t team_second = load<uint32_t>(second + Player::kTeamPointer);
    const uint32_t code = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(second + kPlayerCode)));
    const uint32_t kind = load<uint32_t>(load<uint32_t>(context.address + kContextKinds) + 4 * code);
    uint8_t level = 0;                    // facing level written to the first team
    uint32_t second_level = g_cpu.r[11];  // facing level written to the second team; the caller's r11 until set
    int32_t result = 0;

    // The other's heading after its action's turn offset (negated when its flag bit 1 is set).
    const uint32_t mirrored = (load<uint32_t>(second + kPlayerFlags) >> 1) & 1;
    const uint32_t offset = mirrored != 0 ? -load<uint32_t>(kind + kKindTurn) : load<uint32_t>(kind + kKindTurn);
    const uint32_t heading = (load<uint32_t>(second + kPlayerHeading) + offset) & 0xFFFF;
    const int32_t delta = static_cast<int16_t>(heading - load<uint32_t>(first + kPlayerHeadingGoal));
    const int32_t window = static_cast<uint16_t>(delta >= 0 ? delta : -delta);

    if (window < kWindow) {
        const uint32_t table = load<uint32_t>(context.address + kContextTable);
        const uint32_t first_id = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(first + kPlayerId)));
        const uint32_t second_id = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(second + kPlayerId)));
        const bool both = call_game<uint32_t>(kPairGetField, table, first_id, kPairMask) != 0 &&
                          call_game<uint32_t>(kPairGetField, table, second_id, kPairMask) != 0;
        result = both ? 1 : 0;
        if (result == 1) level = static_cast<uint8_t>(window >= kClose ? 1 : 3);
    } else {
        const bool shared = (static_cast<int32_t>(load<int8_t>(team_first + kTeamMask)) &
                             static_cast<int32_t>(load<int8_t>(team_second + kTeamMask))) != 0;
        result = shared ? 1 : 0;
        if (result == 1) {
            const uint32_t angle_routine = load<uint32_t>(context.address);
            const float dz = load<float>(second + kPlayerZ) - load<float>(first + kPlayerZ);
            const float dx = load<float>(second + kPlayerX) - load<float>(first + kPlayerX);
            const int32_t routine_angle = call_game<int32_t>(angle_routine, dx, dz);
            const uint32_t angle = static_cast<uint16_t>(static_cast<int16_t>(routine_angle));
            const int32_t toward = static_cast<int16_t>(angle - load<uint32_t>(first + kPlayerHeadingGoal));
            if ((toward >= 0 ? toward : -toward) < kClose) {
                second_level = 2;
                level = 2;
            } else {
                const int32_t turn = static_cast<int16_t>(load<uint32_t>(first + kPlayerHeading) - heading);
                const int32_t turn_gap = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
                if (turn_gap > kQuarter) {
                    second_level = 2;
                } else {
                    second_level = turn_gap >= kEighth ? 3 : 0;
                }
                level = 1;
            }
        }
    }
    store<uint8_t>(team_first + kTeamLevel, level);
    store<uint8_t>(team_second + kTeamLevel, static_cast<uint8_t>(second_level));
    return result;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06F95A, ai_check_facing, game::player::check_facing)
