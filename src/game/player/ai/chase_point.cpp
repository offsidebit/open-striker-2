// The chase step of an AI actor (the record ai_guard_step works on: player +0, movement record +4): instead of
// guarding, the actor steers with the heading from an offset point - 51.2 along the team's playing direction and
// 2.785 toward the side of the world point's z - to the world's point (+14720/+14728), handing the offset point to
// ai_steer_to_point. The chase ends (actor +20 cleared) when the ball track entry the actor follows is low. The
// context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSteerToPoint = 0x0C0A408E;       // ai_steer_to_point(actor, mode, heading, x, z)
constexpr uint32_t kAirborneFlags = 0x0C09CEC8;      // player_update_airborne_flags(actor)

constexpr uint32_t kContextAngle = 0;                // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextTeams = 76;               // team record per team slot

constexpr uint32_t kWorldClock = 4;                  // word
constexpr uint32_t kWorldTrack = 152;                // 512 entries of 28 bytes; float +20 is a height
constexpr uint32_t kTrackEntrySize = 28, kTrackIndexMask = 511, kTrackHeight = 20;
constexpr uint32_t kWorldHold = 14680;               // s8: non-zero skips the height test
constexpr uint32_t kWorldPointX = 14720, kWorldPointZ = 14728;   // floats

constexpr uint32_t kTeamDirection = 76;              // float: the team's playing direction along x
constexpr uint32_t kPlayerTeamSlot = 14;             // s8

constexpr uint32_t kActorPlayer = 0, kActorMovement = 4;   // words
constexpr uint32_t kActorLatch = 14;                 // s8
constexpr uint32_t kActorChase = 20;                 // byte: cleared when the chase ends
constexpr uint32_t kActorNear = 22;                  // byte: set when the followed entry is close in time
constexpr uint32_t kActorTrackIndex = 152;           // u16: the followed track entry
constexpr uint32_t kMovementSpeed = 544;             // float
constexpr uint32_t kMovementLow = 556;               // s8: set by the airborne flags

constexpr float kLowHeight = 0x1.638E36p+2f;         // 5.5555549 (0x40B1C71B)
constexpr float kAheadDistance = 0x1.999998p+5f;     // 51.199997 (0x424CCCCC)
constexpr float kSideOffset = 0x1.647AE0p+1f;        // 2.7849998 (0x40323D70)
constexpr float kFastSpeed = 0x1.8A6B4Ep+1f;         // 3.0813997 (0x404535A7)
constexpr uint32_t kSteerMode = 1;
constexpr int32_t kNearFrames = 18;

// What the original leaves in r0 at each exit; its caller passes it on.
constexpr int32_t kLeftEnded = 20, kLeftSteered = 556, kLeftFar = 152, kLeftNear = 22;

}  // namespace

// ai_chase_world_point @0C0A45D4: one chase step of `actor` (see the file comment). After steering, the airborne flags are
// updated; a fast movement (+544 above 3.08) clears the actor's latch, a set latch is normalised to 1, and with the
// movement's low flag the actor is marked near when its track entry is less than 18 ticks ahead of the world clock.
// Returns the value the original leaves in r0 (20, 556, 152 or 22), which ai_guard_step returns in turn.
int32_t ai_chase_world_point(uint32_t actor, ContextPointer context) {
    const uint32_t ctx = context.address;
    SavedMacl macl;          // pushed on entry, popped on exit
    // Two saved registers, two saved floats, pr, macl and the word at +0 (the world, then the heading).
    GuestFrame frame(28);
    const uint32_t local = frame[0];

    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    if (load<int8_t>(world + kWorldHold) == 0) {
        const uint32_t index = load<uint16_t>(actor + kActorTrackIndex) & kTrackIndexMask;
        const uint32_t entry = world + kWorldTrack + kTrackEntrySize * index;
        if (kLowHeight > load<float>(entry + kTrackHeight)) {
            store<uint8_t>(actor + kActorChase, 0);
            return kLeftEnded;
        }
    }

    const uint32_t player = load<uint32_t>(actor + kActorPlayer);
    const uint32_t movement = load<uint32_t>(actor + kActorMovement);
    const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSlot));
    const float ahead = load<float>(team + kTeamDirection) * kAheadDistance;
    const float side = load<float>(load<uint32_t>(ctx + kContextWorld) + kWorldPointZ) > 0.0f ? kSideOffset
                                                                                             : -kSideOffset;
    const uint32_t pointWorld = load<uint32_t>(ctx + kContextWorld);
    store<uint32_t>(local, pointWorld);
    const float dz = load<float>(pointWorld + kWorldPointZ) - side;
    const float dx = load<float>(pointWorld + kWorldPointX) - ahead;
    // The angle function gets the player in its first register, as the original leaves it.
    const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
    const int16_t heading = static_cast<int16_t>(call_game<int32_t>(angleFunction, player, dx, dz));
    store<int16_t>(local, heading);
    call_game<void>(kSteerToPoint, actor, kSteerMode, static_cast<uint32_t>(static_cast<uint16_t>(heading)), ahead,
                    side);
    call_game<void>(kAirborneFlags, actor);

    if (load<float>(movement + kMovementSpeed) > kFastSpeed) {
        store<uint8_t>(actor + kActorLatch, 0);
    } else if (load<int8_t>(actor + kActorLatch) != 0) {
        store<uint8_t>(actor + kActorLatch, 1);
    }
    if (load<int8_t>(movement + kMovementLow) == 0) return kLeftSteered;
    const int32_t lead = static_cast<int32_t>(static_cast<uint32_t>(load<uint16_t>(actor + kActorTrackIndex)) -
                                              load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldClock));
    if (lead >= kNearFrames) return kLeftFar;
    store<uint8_t>(actor + kActorNear, 1);
    return kLeftNear;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A45D4, ai_chase_world_point, game::player::ai_chase_world_point)
