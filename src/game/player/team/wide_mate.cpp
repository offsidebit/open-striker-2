// Whether a team-mate out wide is a usable option for the player: the team-mate nearest to a point ahead of the
// player must be hardly farther from that point than the player himself, stand close to a touchline while the player
// does not, and lie within about 135 degrees of the AI record's heading. The AI record supplies the heading, the
// point's polar offset and the current action entry; which decision uses the answer is not established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAngleInsideArc = 0x0C102404;   // player_angle_inside_arc(team, heading, z, arc)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kNearestMate = 0x0C0E1B1A;      // team_find_nearest_excl1(team, excluded slot, 1, x, z)
constexpr int8_t kNoPlayer = -2;

// AI record.
constexpr uint32_t kEntryIndex = 132;     // u8: index of the current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryBusy = 37;       // s8 in the entry: non-zero = no option
constexpr uint32_t kAction = 136;         // word: pointer to the current action descriptor
constexpr uint32_t kOffsetAngle = 148;    // word: angle of the point's offset
constexpr uint32_t kOffsetRadius = 184;   // float
constexpr uint32_t kHeading = 224;        // s16

// Two action descriptors (in the table at 0C135AE4) for which there is never an option.
constexpr uint32_t kActionTable = 0x0C135AE4;
constexpr uint32_t kExcludedActionA = kActionTable + 2112, kExcludedActionB = kActionTable + 2208;

// Player record.
constexpr uint32_t kSlot = 12, kTeamIndex = 14;  // s8
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;

// The game's distance: below the epsilon the square root is skipped.
float planar_distance(float dx, float dz) {
    const float kEpsilon = float_from_bits(0x33D6BF94);  // 1e-7
    const float sumSquares = dx * dx + dz * dz;
    return kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
}

}  // namespace

// Returns 1 when the option exists, 0 otherwise (`ai` is the AI record, `player` its player record).
int32_t player_wide_mate_option(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 64;  // three registers, fr12..fr15, pr, MACL and seven local words
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalInArc = 8, kLocalEntry = 12;
    const float kArc = -22.5f;
    const float kMaxExtraDistance = 6.0f;
    const float kPlayerMaxWidth = 27.0f, kMateMinWidth = 26.0f;
    constexpr uint32_t kMaxTurn = 24575;  // about 135 degrees in 16-bit angle units

    // The original saves MACL around its own multiply (whose product its callees see) and its calls.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t entry = ai + multiply_u16(kEntrySize, load<uint8_t>(ai + kEntryIndex));
    store<uint32_t>(frame[kLocalEntry], entry);
    const uint32_t action = load<uint32_t>(ai + kAction);

    const uint32_t team = ctx.team(load<int8_t>(player + kTeamIndex));
    store<uint32_t>(frame[kLocalInArc], call_game<uint32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kHeading),
                                                            load<float>(player + kPositionZ), kArc));
    call_game<void>(kPolarOffset, load<uint32_t>(ai + kOffsetAngle), frame[kLocalX], frame[kLocalZ],
                    load<float>(player + kPositionX), load<float>(player + kPositionZ),
                    load<float>(ai + kOffsetRadius));
    const int32_t nearest = call_game<int32_t>(kNearestMate, static_cast<int32_t>(load<int8_t>(player + kTeamIndex)),
                                               static_cast<int32_t>(load<int8_t>(player + kSlot)), 1,
                                               load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));

    if (static_cast<int8_t>(nearest) == kNoPlayer) return 0;
    if (load<uint32_t>(frame[kLocalInArc]) == 0) return 0;
    if (load<int8_t>(load<uint32_t>(frame[kLocalEntry]) + kEntryBusy) != 0) return 0;
    if (action == kExcludedActionA || action == kExcludedActionB) return 0;

    const uint32_t mate = ctx.player(static_cast<int8_t>(nearest));
    const float pointX = load<float>(frame[kLocalX]), pointZ = load<float>(frame[kLocalZ]);
    const float mateDistance =
        planar_distance(load<float>(mate + kPositionX) - pointX, load<float>(mate + kPositionZ) - pointZ);
    const float ownDistance =
        planar_distance(load<float>(player + kPositionX) - pointX, load<float>(player + kPositionZ) - pointZ);
    if (!(kMaxExtraDistance > mateDistance - ownDistance)) return 0;
    if (!(kPlayerMaxWidth > std::fabs(load<float>(player + kPositionZ)))) return 0;
    if (!(std::fabs(load<float>(mate + kPositionZ)) > kMateMinWidth)) return 0;

    // The direction to the team-mate relative to the AI heading. The original asks the context's direction routine
    // once for the sign and once more for the magnitude.
    const auto relative_direction = [&]() {
        const uint32_t routine = load<uint32_t>(context.address);
        const float dz = load<float>(mate + kPositionZ) - load<float>(player + kPositionZ);
        const float dx = load<float>(mate + kPositionX) - load<float>(player + kPositionX);
        const uint32_t direction = static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
        const int32_t heading = load<int16_t>(ai + kHeading);
        return static_cast<int16_t>(direction - static_cast<uint32_t>(heading));
    };
    const uint32_t turn = relative_direction() >= 0 ? static_cast<uint32_t>(relative_direction())
                                                    : 0u - static_cast<uint32_t>(relative_direction());
    return (turn & 0xFFFF) >= kMaxTurn ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B4124, player_wide_mate_option, game::player::player_wide_mate_option)
