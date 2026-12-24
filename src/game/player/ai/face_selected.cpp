// Turning a player to face the match's selected player (the player index the match record keeps at +188, with its
// side at +192) when that player is on the same side and already within an eighth of a turn of the current heading.
// Called from the big per-player AI updates (0C06B88A, 0C06E0F6). The context (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "math/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextMatch = 8;          // word: match record
constexpr uint32_t kContextPlayers = 196;      // one player record word per player index
constexpr uint32_t kMatchSelected = 188;       // word: selected player index, -2 for none
constexpr uint32_t kMatchSelectedSide = 192;   // word: side of the selection

constexpr uint32_t kPlayerSide = 12;           // s8
constexpr uint32_t kPlayerHeading = 44;        // word holding a 16-bit binary angle
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr int32_t kNoSelection = -2;
constexpr uint32_t kTurnLimit = 8191;          // an eighth of a turn (0x10000 units)
constexpr float kMinusZero = -0.0f;            // the original adds -0.0 to both components before the call

}  // namespace

// ai_face_selected @0C06D42A: turns the player to the selected one. The difference to the heading is folded to its absolute value as a 16-bit number; below 8191 the heading becomes the angle.
void ai_face_selected(uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;

    const uint32_t match = load<uint32_t>(ctx + kContextMatch);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    if (load<int32_t>(match + kMatchSelectedSide) != side) return;
    if (load<int32_t>(match + kMatchSelected) == kNoSelection) return;
    const uint32_t selectedIndex = load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSelected);
    const uint32_t selected = load<uint32_t>(ctx + kContextPlayers + 4 * selectedIndex);

    const float dz = load<float>(selected + kPlayerZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(selected + kPlayerX) - load<float>(player + kPlayerX);
    const uint32_t angle = static_cast<uint16_t>(call::math_atan2_fixed(dx + kMinusZero, dz + kMinusZero));
    const int32_t difference = static_cast<int16_t>(angle - load<uint32_t>(player + kPlayerHeading));
    const uint32_t turn = static_cast<uint32_t>(difference >= 0 ? difference : -difference);
    if (static_cast<int32_t>(turn & 0xFFFF) >= static_cast<int32_t>(kTurnLimit)) return;
    store<uint32_t>(player + kPlayerHeading, angle);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06D42A, ai_face_selected, game::player::ai_face_selected)
