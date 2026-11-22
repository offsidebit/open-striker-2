// The per-frame step of an AI "seek" record {actor, mover, ...}: depending on the match phase it sends the mover to a
// point on its side's line facing the focus record, onto the actor's own position, or hands over to the generic
// move-toward-target step. The context (r14) is a ContextPointer; its first word is the game's angle routine
// (math_atan2_fixed in the AI context: dx, dz -> 16-bit angle, reading only fr4/fr5), as in ai/offset_blend.cpp.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;     // player_set_target_pos(player, force, heading, x, z)
constexpr uint32_t kMoveTowardTarget = 0x0C0A0C7C; // ai_guard_step(seek record, mode): generic move-toward-target step

// Fields of the match context.
constexpr uint32_t kContextFocus = 24;      // word: record with a side byte (+8) and a position (+28, +32)
constexpr uint32_t kContextPhase = 52;      // word: record whose s16 at +16 is the match phase
constexpr uint32_t kContextTeams = 76;      // words: team records indexed by a player's s8 at +14

constexpr uint32_t kPhaseCode = 16;         // s16 in the phase record
constexpr uint32_t kFocusSide = 8;          // u8
constexpr uint32_t kFocusX = 28, kFocusZ = 32;
constexpr uint32_t kTeamDirection = 76;     // float: times 51.2 gives the x of the team's line (meaning assumed)

// Fields of the seek record.
constexpr uint32_t kSeekActor = 0;          // word: player record whose side and position are used
constexpr uint32_t kSeekMover = 4;          // word: player record that gets the target point
constexpr uint32_t kSeekFlag = 14;          // byte, cleared in phase 9

// Fields of a player record.
constexpr uint32_t kPlayerTeamIndex = 14;   // s8: index into the context's team records
constexpr uint32_t kPlayerSide = 15;        // s8: compared with the focus record's side byte
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

}  // namespace

// ai_seek_position_step @0C0A4752: in phase 5, when the actor's side matches the focus record's, the mover is sent (force 4)
// to (direction * 51.2, 0) on its side with the heading from that point toward the focus position. In phase 9 the
// seek record's flag is cleared and the mover is sent (force 1) to the actor's position with the actor's heading.
// Every other case - including phase 5 with another side - is the generic step sub_0c0a0c7c(seek, 1). All three
// end in a tail jump; the result the callee leaves is not used by any caller.
void seek_position_step(uint32_t seek, ContextPointer context) {
    constexpr int16_t kPhaseSidePoint = 5, kPhaseOnActor = 9;
    constexpr uint32_t kForceSidePoint = 4, kForceOnActor = 1, kMoveMode = 1;
    constexpr float kLineDistance = 0x1.999998p+5f;   // game value 51.1999969 (0x424CCCCC)
    constexpr float kNegativeZero = -0.0f;           // the original adds it to the focus z

    const uint32_t actor = load<uint32_t>(seek + kSeekActor);
    const uint32_t mover = load<uint32_t>(seek + kSeekMover);
    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) == kPhaseSidePoint) {
        const uint32_t focus = load<uint32_t>(context.address + kContextFocus);
        // An unsigned byte against a sign-extended one: an actor byte >= 0x80 never matches.
        if (static_cast<uint32_t>(load<uint8_t>(focus + kFocusSide)) ==
            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(actor + kPlayerSide)))) {
            const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
            const uint32_t team_record =
                load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
            const float line_x = load<float>(team_record + kTeamDirection) * kLineDistance;
            uint32_t heading;
            {
                // Two saved registers, a saved float, the return address and one scratch word; the original keeps
                // the focus record in that word across the call and then the angle.
                GuestFrame frame(20);
                const uint32_t focus_again = load<uint32_t>(context.address + kContextFocus);
                store<uint32_t>(frame[0], focus_again);
                const float dz = load<float>(focus_again + kFocusZ) + kNegativeZero;
                const float dx = load<float>(focus_again + kFocusX) - line_x;
                const uint32_t angle_routine = load<uint32_t>(context.address);
                const int32_t angle = static_cast<int16_t>(call_game<int32_t>(angle_routine, dx, dz));
                store<uint16_t>(frame[0], static_cast<uint16_t>(angle));
                heading = static_cast<uint32_t>(angle) & 0xFFFF;
            }
            tail_call_game<void>(kSetTargetPos, mover, kForceSidePoint, heading, line_x, 0.0f);
            return;
        }
    }
    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) == kPhaseOnActor) {
        store<uint8_t>(seek + kSeekFlag, 0);
        tail_call_game<void>(kSetTargetPos, mover, kForceOnActor, load<uint32_t>(actor + kPlayerHeading),
                             load<float>(actor + kPlayerX), load<float>(actor + kPlayerZ));
        return;
    }
    tail_call_game<void>(kMoveTowardTarget, seek, kMoveMode);
}

// ai_enter_seek: puts a seek record into the seek state (slot 11 of the action dispatcher): unless it already is in
// it, the state becomes 7 and the seek step runs at once. In match phase 2 its byte +9 is cleared. Either way the
// mover's AI state code (read before the step runs) becomes 7. Returns 964, the value the original leaves in r0.
int32_t enter_seek(uint32_t seek, ContextPointer context) {
    constexpr uint32_t kSeekState = 11;        // byte
    constexpr uint32_t kSeekByte9 = 9;         // byte, cleared in phase 2
    constexpr uint32_t kMoverStateCode = 964;  // byte of the mover: its AI state code
    constexpr uint8_t kStateSeek = 7;
    constexpr int16_t kPhaseClear = 2;
    constexpr uint32_t kSeekStep = 0x0C0A4752;  // seek_position_step(seek), below
    GuestFrame frame(12);  // saved register, return address and the mover
    const uint32_t mover = load<uint32_t>(seek + kSeekMover);
    store<uint32_t>(frame[0], mover);
    if (load<uint8_t>(seek + kSeekState) != kStateSeek) {
        store<uint8_t>(seek + kSeekState, kStateSeek);
        call_game<void>(kSeekStep, seek);
    }
    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) == kPhaseClear) {
        store<uint8_t>(seek + kSeekByte9, 0);
    }
    store<uint8_t>(load<uint32_t>(frame[0]) + kMoverStateCode, kStateSeek);
    return static_cast<int32_t>(kMoverStateCode);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A06DC, ai_enter_seek, game::player::enter_seek)
VS2_GAME_FUNCTION(0x0C0A4752, ai_seek_position_step, game::player::seek_position_step)
