// Turning a player to face the match's selected player (the player index the match record keeps at +188, with its
// side at +192) when that player is on the same side and already within an eighth of a turn of the current heading.
// Called from the big per-player AI updates (0C06B88A, 0C06E0F6). The context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextAngle = 0;          // word: the angle function, (dx, dz) -> binary angle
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

// sub_0c06d42a @0C06D42A. The direction (dx, dz, -1) is kept in a stack vector; the angle is taken four times from
// it (each time behind a test that its third component is negative, which it always is - when it is not, the
// original takes the stack word after the vector instead, so the rewrite does too). The difference to the heading
// is folded to its absolute value as a 16-bit number; below 8191 the heading becomes the angle.
void ai_face_selected(uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(24);   // r13, the return address and four local words
    const uint32_t vectorX = frame[0], vectorZ = frame[4], vectorY = frame[8], afterVector = frame[12];

    const uint32_t match = load<uint32_t>(ctx + kContextMatch);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    if (load<int32_t>(match + kMatchSelectedSide) != side) return;
    if (load<int32_t>(match + kMatchSelected) == kNoSelection) return;
    const uint32_t selectedIndex = load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSelected);
    const uint32_t selected = load<uint32_t>(ctx + kContextPlayers + 4 * selectedIndex);

    const float dz = load<float>(selected + kPlayerZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(selected + kPlayerX) - load<float>(player + kPlayerX);
    store<float>(vectorX, dx);
    store<float>(vectorZ, dz);
    store<float>(vectorY, -1.0f);

    // The angle to the selected player as the 16-bit value the original keeps (only the low half matters below).
    const auto angle = [&]() -> uint32_t {
        if (!(0.0f > load<float>(vectorY))) return load<uint32_t>(afterVector);
        const float x = load<float>(vectorX) + kMinusZero;
        const float z = load<float>(vectorZ) + kMinusZero;
        const int16_t result = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(ctx + kContextAngle), x, z));
        return static_cast<uint16_t>(result);
    };
    const auto difference = [&](uint32_t to) {
        return static_cast<int16_t>(to - load<uint32_t>(player + kPlayerHeading));
    };

    uint32_t turn;
    if (difference(angle()) >= 0) {
        turn = static_cast<uint32_t>(static_cast<int32_t>(difference(angle())));
    } else {
        turn = static_cast<uint32_t>(-static_cast<int32_t>(difference(angle())));
    }
    if (static_cast<int32_t>(turn & 0xFFFF) >= static_cast<int32_t>(kTurnLimit)) return;
    store<uint32_t>(player + kPlayerHeading, angle() & 0xFFFF);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06D42A, ai_face_selected, game::player::ai_face_selected)
