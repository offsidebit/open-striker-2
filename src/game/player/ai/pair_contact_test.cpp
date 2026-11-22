// The last step of contact planning: a plan record built by ai_plan_pair_contact (two point addresses, a step count,
// a heading, and two sides at +0x10 and +0x20, each a record address, a share of the distance and two scales) is
// tested against a player, and the result is written to a candidate record: whether the contact needs a turn, the
// direction of the contact scaled to its length, and the step count when it is within reach. The context (r14) is
// the match context.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairScales = 0x0C066B8A;     // ai_pair_scales(player, plan): sets the scales of both sides
constexpr uint32_t kPairPositions = 0x0C068FF4;  // player_pair_positions(first, second, &firstOut, &secondOut)

// Player record.
constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;   // floats: position

// Points (x, y, z floats).
constexpr uint32_t kPointX = 0, kPointZ = 8;

// Plan record.
constexpr uint32_t kPlanFrom = 0, kPlanTo = 4;   // words: point addresses
constexpr uint32_t kPlanSteps = 8;               // word
constexpr uint32_t kPlanHeading = 12;            // s16: binary angle the contact is planned at
constexpr uint32_t kPlanOwnSide = 0x10;          // word: record of the player's side
constexpr uint32_t kPlanOwnShare = 0x14;         // float: the player's share of the distance
constexpr uint32_t kPlanOwnScale = 0x18;         // float: scale of the player's reach, straight
constexpr uint32_t kPlanOwnTurnedScale = 0x1C;   // float: the same when the contact needs a turn
constexpr uint32_t kPlanOptionSide = 0x20;       // word: record of the option's side
constexpr uint32_t kPlanOptionShare = 0x24;      // float
constexpr uint32_t kPlanOptionScale = 0x28;      // float
constexpr uint32_t kPlanOptionTurnedScale = 0x2C;  // float

// Candidate record (the result).
constexpr uint32_t kCandidateSteps = 0;          // word: the plan's step count when within reach, else 0
constexpr uint32_t kCandidateTurned = 4;         // s8: 1 when the contact heading is a quarter turn or more away
constexpr uint32_t kCandidateDirX = 8;           // float: sine of the heading, times the length
constexpr uint32_t kCandidateDirZ = 12;          // float: cosine of the heading, times the length
constexpr uint32_t kCandidateLength = 16;        // float
constexpr uint32_t kCandidateHeading = 20;       // word: binary angle of the direction (16 bits)

constexpr int32_t kTurnLimit = 16383;            // just under a quarter turn
constexpr float kNegativeZero = -0.0f;           // 0x80000000, added to both coordinates of the first heading
constexpr float kRelativeW = -1.0f;              // third word of the relative points (fldi1 / fneg)

constexpr int32_t kWithinReach = 1, kOutOfReach = 3, kOutOfReachTurned = 4;

// Frame: r13..r9, pr and 64 bytes of locals.
constexpr uint32_t kFrameBytes = 88;
constexpr uint32_t kLocalOwnReach = 0;           // float from player_pair_positions (own side)
constexpr uint32_t kLocalOptionReach = 4;        // float from player_pair_positions (option side)
constexpr uint32_t kLocalFromPoint = 8;          // word: copy of the plan's first point address
constexpr uint32_t kLocalToPoint = 12;           // word: copy of the plan's second point address
constexpr uint32_t kLocalDelta = 16;             // three floats: second relative point minus the first
constexpr uint32_t kLocalUnwritten = 28;         // word this function never writes
constexpr uint32_t kLocalToRelative = 32;        // three floats: second point relative to the player
constexpr uint32_t kLocalFromRelative = 48;      // three floats: first point relative to the player

// Heading from the plan's first point to its second (both copied to the frame first, as the original does).
uint32_t point_heading(ContextPointer context, uint32_t plan, const GuestFrame& frame) {
    const uint32_t to = load<uint32_t>(plan + kPlanTo);
    store<uint32_t>(frame[kLocalToPoint], to);
    const uint32_t from = load<uint32_t>(plan + kPlanFrom);
    store<uint32_t>(frame[kLocalFromPoint], from);
    const float dz = load<float>(to + kPointZ) - load<float>(from + kPointZ);
    const float dx = load<float>(to + kPointX) - load<float>(from + kPointX);
    return static_cast<uint16_t>(context_angle(context, dx, dz));
}

// The candidate's direction: the unit vector of `heading` scaled by the length at `lengthAddress`, then the length
// (read again) and the heading. The original keeps the length in the first float argument register, where it stays
// for its callers.
void store_direction(uint32_t candidate, uint32_t heading, uint32_t lengthAddress) {
    const float length = load<float>(lengthAddress);
    g_cpu.fr.f[4] = length;
    const math::SineCosine unit = math::fsca_sin_cos(heading);
    store<float>(candidate + kCandidateDirX, unit.sin);
    store<float>(candidate + kCandidateDirZ, unit.cos);
    store<float>(candidate + kCandidateDirX, load<float>(candidate + kCandidateDirX) * length);
    store<float>(candidate + kCandidateDirZ, load<float>(candidate + kCandidateDirZ) * length);
    store<float>(candidate + kCandidateLength, load<float>(lengthAddress));
    store<uint32_t>(candidate + kCandidateHeading, heading);
}

}  // namespace

// ai_pair_contact_test @0C066968: tests the plan `plan` of a contact between `player` and an action option, writing
// the result to `candidate`. The contact needs a turn when the heading between the plan's points (taken relative to
// the player) differs from the plan's heading by a quarter turn or more. Each side's share of the distance must not
// exceed its reach (player_pair_positions) times the side's scale for that case. Within reach: returns 1 with the
// step count and the direction scaled to the player's share (zeroed when the share is 0). Out of reach: returns 3
// (no turn) or 4 (turn) with the direction scaled to the player's reach and no steps.
int32_t pair_contact_test(uint32_t player, uint32_t plan, uint32_t candidate, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    call_game(kPairScales, player, plan);

    // Both points relative to the player, as (x, z, -1) triples, and their difference.
    const uint32_t from = load<uint32_t>(plan + kPlanFrom);
    const float fromZ = load<float>(from + kPointZ) - load<float>(player + kPlayerZ);
    const float fromX = load<float>(from + kPointX) - load<float>(player + kPlayerX);
    store<float>(frame[kLocalFromRelative], fromX);
    store<float>(frame[kLocalFromRelative + 4], fromZ);
    store<float>(frame[kLocalFromRelative + 8], kRelativeW);
    const uint32_t to = load<uint32_t>(plan + kPlanTo);
    const float toZ = load<float>(to + kPointZ) - load<float>(player + kPlayerZ);
    const float toX = load<float>(to + kPointX) - load<float>(player + kPlayerX);
    store<float>(frame[kLocalToRelative], toX);
    store<float>(frame[kLocalToRelative + 4], toZ);
    store<float>(frame[kLocalToRelative + 8], kRelativeW);
    store<float>(frame[kLocalDelta], load<float>(frame[kLocalToRelative]) - load<float>(frame[kLocalFromRelative]));
    store<float>(frame[kLocalDelta + 4],
                 load<float>(frame[kLocalToRelative + 4]) - load<float>(frame[kLocalFromRelative + 4]));
    store<float>(frame[kLocalDelta + 8], kRelativeW);
    // The original builds -1 from a 1.0 in the first float argument register; that 1.0 is what remains there if
    // the heading below is not computed.
    g_cpu.fr.f[4] = 1.0f;

    // The third word of the difference is always -1, so the heading is always computed; the original still tests
    // it, and otherwise takes a frame word it never wrote.
    uint32_t heading;
    if (0.0f > load<float>(frame[kLocalDelta + 8])) {
        heading = static_cast<uint16_t>(context_angle(context, load<float>(frame[kLocalDelta]) + kNegativeZero,
                                                      load<float>(frame[kLocalDelta + 4]) + kNegativeZero));
    } else {
        heading = load<uint32_t>(frame[kLocalUnwritten]);
    }
    const int16_t turn = static_cast<int16_t>(heading - static_cast<uint32_t>(load<int16_t>(plan + kPlanHeading)));
    const uint32_t turnSize = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
    store<uint8_t>(candidate + kCandidateTurned, static_cast<int32_t>(turnSize) >= kTurnLimit ? 1 : 0);

    call_game(kPairPositions, load<uint32_t>(plan + kPlanOwnSide), load<uint32_t>(plan + kPlanOptionSide),
              frame[kLocalOwnReach], frame[kLocalOptionReach]);

    // Within reach when neither side's share exceeds its reach times its scale (the turned scales for a turn).
    const int8_t turned = load<int8_t>(candidate + kCandidateTurned);
    const auto side_fits = [&](uint32_t share, uint32_t reach, uint32_t scale) {
        return !(load<float>(plan + share) > load<float>(frame[reach]) * load<float>(plan + scale));
    };
    bool withinReach = false;
    if (turned == 0) {
        withinReach = side_fits(kPlanOwnShare, kLocalOwnReach, kPlanOwnScale) &&
                      side_fits(kPlanOptionShare, kLocalOptionReach, kPlanOptionScale);
    } else if (turned == 1) {
        withinReach = side_fits(kPlanOwnShare, kLocalOwnReach, kPlanOwnTurnedScale) &&
                      side_fits(kPlanOptionShare, kLocalOptionReach, kPlanOptionTurnedScale);
    }

    if (withinReach) {
        if (load<float>(plan + kPlanOwnShare) == 0.0f) {
            store<float>(candidate + kCandidateLength, 0.0f);
            store<float>(candidate + kCandidateDirZ, 0.0f);
            store<float>(candidate + kCandidateDirX, 0.0f);
            store<uint32_t>(candidate + kCandidateHeading, 0);
        } else {
            store_direction(candidate, point_heading(context, plan, frame), plan + kPlanOwnShare);
        }
        store<uint32_t>(candidate + kCandidateSteps, load<uint32_t>(plan + kPlanSteps));
        return kWithinReach;
    }

    store_direction(candidate, point_heading(context, plan, frame), frame[kLocalOwnReach]);
    store<uint32_t>(candidate + kCandidateSteps, 0);
    return load<int8_t>(candidate + kCandidateTurned) == 0 ? kOutOfReach : kOutOfReachTurned;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C066968, ai_pair_contact_test, game::player::pair_contact_test)
