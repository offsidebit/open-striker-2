// Two searches for a free heading of a pair record (word +0: the player, word +4: its AI record). Both succeed
// with the heading stored through `out` when the team's nearest outfield players are placed right, the heading is
// close enough to the AI's aim heading (+680) and ai_cone_clear_both_sides finds the cone around it free.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kNearestInHalf = 0x0C0A27E8;   // team_nearest_outfield_in_half(side, &slot; x, z) -> distance
constexpr uint32_t kNearestInLane = 0x0C0E1936;   // player_nearest_in_lane(side, flag; x0, z0, x1, z1, from, to)
constexpr uint32_t kConeClear = 0x0C0A1E4A;       // ai_cone_clear_both_sides(record, heading) -> non-zero if free
constexpr uint32_t kBlendCompare = 0x0C067C40;    // match_blend_and_compare_slots(-, player) -> byte

constexpr uint32_t kRecordPlayer = 0, kRecordAi = 4;
constexpr uint32_t kPlayerSide = 14, kPlayerOtherSide = 15;  // s8: team indices
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kAiAimHeading = 680;           // s16
constexpr uint32_t kAiBlendSlots = 628;           // handed to match_blend_and_compare_slots, which ignores it
constexpr uint32_t kContextPlayers = 196;

constexpr float kMaxOwnDistance = 20.0f;          // own nearest player at most this far
constexpr float kMinOtherDistance = 12.0f;        // the other side's nearest at least this far from the mate
constexpr float kLaneFrom = 0.0f, kLaneTo = 8.0f;
constexpr int32_t kLaneFlag = 1;
constexpr int32_t kNoPlayer = -2;
constexpr int32_t kWideWindow = 16383, kNarrowWindow = 12287, kFineWindow = 4095;

uint32_t heading(ContextPointer context, float dx, float dz) {
    return static_cast<uint16_t>(context_angle(context, dx, dz));
}

int32_t aim_difference(uint32_t ai, uint32_t direction) {
    return static_cast<int16_t>(load<int16_t>(ai + kAiAimHeading) - direction);
}

uint32_t accept(uint32_t record, uint32_t direction, uint32_t out) {
    if (call_game<uint32_t>(kConeClear, record, direction) == 0) return 0;
    store<uint32_t>(out, direction);
    return 1;
}

}  // namespace

// ai_find_clear_target_heading @0C0A3878: towards the own team's nearest outfield player of (x, z), when that
// player is within 20 of it, the other side's nearest is at least 12 from that mate, nobody of the other side is
// in the lane to the mate, and the heading is within a quarter turn of the aim heading.
uint32_t find_clear_target_heading(uint32_t record, uint32_t out, ContextPointer context, float x, float z) {
    GuestFrame frame(28);   // three registers, pr; the nearest slot, `out` and the AI record at frame[0..8]
    store<uint32_t>(frame[4], out);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    store<uint32_t>(frame[8], ai);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    if (call_game<float>(kNearestInHalf, side, frame[0], x, z) > kMaxOwnDistance) return 0;

    const uint32_t mate = load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(frame[0]));
    const int32_t otherSide = load<int8_t>(player + kPlayerOtherSide);
    const float mateX = load<float>(mate + kPlayerX), mateZ = load<float>(mate + kPlayerZ);
    if (kMinOtherDistance > call_game<float>(kNearestInHalf, otherSide, frame[0], mateX, mateZ)) return 0;
    if (call_game<int32_t>(kNearestInLane, static_cast<int32_t>(load<int8_t>(player + kPlayerOtherSide)), kLaneFlag,
                           load<float>(player + kPlayerX), load<float>(player + kPlayerZ),
                           load<float>(mate + kPlayerX), load<float>(mate + kPlayerZ), kLaneFrom,
                           kLaneTo) != kNoPlayer) {
        return 0;
    }
    const uint32_t direction = heading(context, load<float>(mate + kPlayerX) - load<float>(player + kPlayerX),
                                       load<float>(mate + kPlayerZ) - load<float>(player + kPlayerZ));
    const int32_t difference = aim_difference(load<uint32_t>(frame[8]), direction);
    if (static_cast<uint16_t>(difference < 0 ? -difference : difference) > kWideWindow) return 0;
    return accept(record, direction, load<uint32_t>(frame[4]));
}

// ai_find_clear_target_narrow @0C0A393E: towards (x, z) itself, when the own team's nearest outfield player of it
// is within 20, the heading is within 12287 of the aim heading and, by match_blend_and_compare_slots, at most 4095
// past it on one side (result 1: above, else below).
uint32_t find_clear_target_narrow(uint32_t record, uint32_t out, ContextPointer context, float x, float z) {
    GuestFrame frame(40);   // five registers, two floats, pr; the nearest slot and `out` at frame[0] / frame[4]
    store<uint32_t>(frame[4], out);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);
    if (call_game<float>(kNearestInHalf, static_cast<int32_t>(load<int8_t>(player + kPlayerSide)), frame[0], x, z) >
        kMaxOwnDistance) {
        return 0;
    }
    const uint32_t direction = heading(context, x - load<float>(player + kPlayerX), z - load<float>(player + kPlayerZ));
    const int32_t difference = aim_difference(ai, direction);
    if ((difference < 0 ? -difference : difference) > kNarrowWindow) return 0;
    const uint8_t above = static_cast<uint8_t>(call_game<uint32_t>(kBlendCompare, ai + kAiBlendSlots, player));
    if (above == 1) {
        if (difference > kFineWindow) return 0;
    } else if (!(difference >= -kFineWindow)) {
        return 0;
    }
    return accept(record, direction, load<uint32_t>(frame[4]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3878, ai_find_clear_target_heading, game::player::find_clear_target_heading)
VS2_GAME_FUNCTION(0x0C0A393E, ai_find_clear_target_narrow, game::player::find_clear_target_narrow)
