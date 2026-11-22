// Per-frame tracking helpers of a player: movement deltas, facing latch and animation key stepping.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;  // floats of the object a player record points to (+0x00)

int32_t sign_of(int32_t value) { return value >= 0 ? 1 : -1; }

uint16_t abs_low16(int32_t value) { return static_cast<uint16_t>(value >= 0 ? value : 0u - static_cast<uint32_t>(value)); }

}  // namespace

// Steps a pointer through 0x3C-byte keyframe records: moves it on while the record's time (u16 at +4) is not greater
// than the animation frame (+0x4A0), at most `count` times. When every record was passed (the pointer ran off the
// end) it is moved back one record. Does nothing for fewer than two records.
void player_anim_advance_keys(uint32_t player, uint32_t cursorAddress, int32_t count) {
    constexpr uint32_t kFrame = 0x4A0;
    constexpr uint32_t kKeySize = 0x3C, kKeyTime = 4;
    if (count <= 1) return;
    int32_t passed = 0;
    for (;;) {
        const uint32_t key = load<uint32_t>(cursorAddress);
        const float time = static_cast<float>(load<uint16_t>(key + kKeyTime));
        if (time > load<float>(player + kFrame)) break;
        store<uint32_t>(cursorAddress, load<uint32_t>(cursorAddress) + kKeySize);
        ++passed;
        if (passed >= count) break;
    }
    if (passed == count) store<uint32_t>(cursorAddress, load<uint32_t>(cursorAddress) - kKeySize);
}

// Distance and heading from the player's tracked object (record word +0x00) to its two target points (+0x20C/+0x210
// and +0x230/+0x234). Keeps the previous distance (+0x224) and stores the new one (+0x220, 0 when the squared
// distance is below a tiny threshold) and both headings (+0x21C, +0x238; low 16 bits of the vtable-style routine at
// *context, called with the target minus the object position).
void player_update_move_delta(uint32_t player, ContextPointer context) {
    GuestFrame frame(12);  // saved r12, r13 and pr
    constexpr uint32_t kTargetX = 0x20C, kTargetZ = 0x210;
    constexpr uint32_t kDistance = 0x220, kPreviousDistance = 0x224;
    constexpr uint32_t kHeading = 0x21C, kSecondHeading = 0x238;
    constexpr uint32_t kSecondTargetX = 0x230, kSecondTargetZ = 0x234;
    const float kCoincidentSquared = float_from_bits(0x33D6BF94);
    const uint32_t object = load<uint32_t>(player);
    store<float>(player + kPreviousDistance, load<float>(player + kDistance));
    float dx = load<float>(object + kPositionX) - load<float>(player + kTargetX);
    float dz = load<float>(object + kPositionZ) - load<float>(player + kTargetZ);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    store<float>(player + kDistance, kCoincidentSquared > squared ? 0.0f : std::sqrt(squared));
    uint32_t angle_routine = load<uint32_t>(context.address);
    const float firstX = load<float>(player + kTargetX) - load<float>(object + kPositionX);
    const float firstZ = load<float>(player + kTargetZ) - load<float>(object + kPositionZ);
    const int32_t heading = call_game<int32_t>(angle_routine, firstX, firstZ);
    store<uint32_t>(player + kHeading, static_cast<uint16_t>(heading));
    angle_routine = load<uint32_t>(context.address);  // reloaded before the second call
    const float secondX = load<float>(player + kSecondTargetX) - load<float>(object + kPositionX);
    const float secondZ = load<float>(player + kSecondTargetZ) - load<float>(object + kPositionZ);
    const int32_t secondHeading = call_game<int32_t>(angle_routine, secondX, secondZ);
    store<uint32_t>(player + kSecondHeading, static_cast<uint16_t>(secondHeading));
}

// Latches the facing word (+0x84) into +0x70. A nearly unchanged heading target keeps stepping: when the
// 16-bit difference of the target word (+0x34) from the facing, and of the second word (+0xF4) from it, lie in the
// same direction, the latch moves at most 0x1555 (a twelfth of a turn) per call towards the larger one.
void player_update_facing_latch(uint32_t player, ContextPointer context) {
    constexpr uint32_t kActive = 0x08;
    constexpr uint32_t kMode = 0x65;       // s8, 1 enables the stepping
    constexpr uint32_t kHold = 0x344;      // u8
    constexpr uint32_t kLink = 0x278;      // pointer to a record whose byte +0x18 can force the plain latch
    constexpr uint32_t kLinkFlag = 0x18;
    constexpr uint32_t kTarget = 0x34;
    constexpr uint32_t kFacing = 0x84;
    constexpr uint32_t kSecond = 0xF4;
    constexpr uint32_t kLatch = 0x70;
    constexpr uint32_t kStateSwitch = 0x98;  // word in the match state record
    constexpr uint32_t kObjectPointer = 0x18;
    constexpr uint32_t kObjectFlag = 0x0A;
    constexpr int32_t kStep = 5461;
    const MatchContext ctx(context);
    const int32_t facing = load<int16_t>(player + kFacing);
    const auto latch_facing = [&]() { store<uint32_t>(player + kLatch, static_cast<uint16_t>(facing)); };
    if (load<uint32_t>(player + kActive) == 0 || load<int8_t>(player + kMode) != 1) return latch_facing();
    if (load<uint8_t>(player + kHold) == 1) {
        const uint32_t link = load<uint32_t>(player + kLink);
        if (static_cast<uint8_t>(load<int8_t>(link + kLinkFlag)) == 1) return latch_facing();
    }
    const int32_t a = static_cast<int16_t>(load<uint32_t>(player + kTarget) - static_cast<uint32_t>(facing));
    const int32_t b = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(player + kSecond)) -
                                           static_cast<uint32_t>(facing));
    if (load<uint32_t>(ctx.state() + kStateSwitch) == 1) return latch_facing();
    if (static_cast<uint8_t>(load<int8_t>(load<uint32_t>(context.address + kObjectPointer) + kObjectFlag)) == 1) {
        return latch_facing();
    }
    const auto stepped = [&](int32_t direction) {
        const uint32_t mul = static_cast<uint16_t>(direction) * static_cast<uint16_t>(kStep);
        store<uint32_t>(player + kLatch, static_cast<uint16_t>(mul + static_cast<uint32_t>(facing)));
    };
    if (sign_of(a) == sign_of(b) && !(abs_low16(b) > abs_low16(a))) {
        if (abs_low16(b) > kStep) return stepped(sign_of(b));
        store<uint32_t>(player + kLatch, static_cast<uint16_t>(load<int16_t>(player + kSecond)));
        return;
    }
    if (abs_low16(a) > kStep) return stepped(sign_of(a));
    store<uint32_t>(player + kLatch, static_cast<uint16_t>(load<uint32_t>(player + kTarget)));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EF0CE, player_anim_advance_keys, game::player::player_anim_advance_keys)
VS2_GAME_FUNCTION(0x0C0E6494, player_update_move_delta, game::player::player_update_move_delta)
VS2_GAME_FUNCTION(0x0C0E65C4, player_update_facing_latch, game::player::player_update_facing_latch)
