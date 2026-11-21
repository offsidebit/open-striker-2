// Follow step toward an event of the world's event ring (ai_follow_event_point_step, called by the slot-1 and slot-12
// steps). Starting from the step's planned event index (+152, at least two events ahead of the ring counter) and
// only while the ball is not well wide of the player, it finds an event on the pitch (|x| < 52, or near the centre
// line when the ball is in a corner zone), then walks back along the ring from a point 0.6 ahead of the player:
//  * when the events approach that point (or the ball is in a corner zone, or out wide), it stops at the closest
//    one - the step before the distance grows again or the event rises above 2.85;
//  * otherwise it stops at the first event beyond the point in x (away from the centre) or raised.
// The event found becomes the follow target (+144) when the player's side classifies it in flags 0x20/0x40 and it
// is within 6.5 of the centre line in z; the target and speed level are then refreshed. Returns 1 when a target
// was set, else 0.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "player/fields.h"

namespace vs2::game::player {

using gfx::vector_unit::planar_length_squared;
namespace {

constexpr uint32_t kEventXyz = 0x0C070F50;          // match_event_get_xyz(world, index, &x, &y, &z on the stack)
constexpr uint32_t kEventXz = 0x0C070F2E;           // match_event_get_xz(world, index, &x, &z)
constexpr uint32_t kInCornerZone = 0x0C0A487A;      // player_in_corner_zone(x, z) -> int
constexpr uint32_t kActionCodeAtLeast71 = 0x0C09CB84;  // player_target_action_code_ge_71(step) -> int
constexpr uint32_t kCopyContextPoint = 0x0C068958;  // ai_copy_context_point(&point, key, player, 0)
constexpr uint32_t kOffsetByAngle = 0x0C0A46E0;     // math_offset_point_by_angle(step, &x, &z, x, z, distance)
constexpr uint32_t kClassifyPoint = 0x0C100564;     // player_classify_point(team, x, z) -> flag bits
constexpr uint32_t kRefreshTarget = 0x0C0A2E9A;     // ai_follow_refresh_target(step)
constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;   // ai_store_speed_level(step)

// Saved r8..r13 (24), fr14, fr15, pr and macl (16), then 44 bytes of locals.
constexpr uint32_t kFrameBytes = 24 + 16 + 44;
constexpr uint32_t kEventZ = 0, kEventX = 4, kEventY = 8;   // the event read last
constexpr uint32_t kAheadX = 12, kAheadZ = 20;               // the point 0.6 ahead of the player
constexpr uint32_t kContextX = 36, kContextZ = 40;           // ai_copy_context_point's result

// The step record, its player and AI record.
constexpr uint32_t kStepPlayer = 0, kStepAi = 4;
constexpr uint32_t kStepTarget = 144;       // word: the event index followed
constexpr uint32_t kStepPlanned = 152;      // u16: the event index planned
constexpr uint32_t kPlayerSide = 14;        // s8: index into the context's teams
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kAiAction = 628;         // the AI's action record (a pointer; its u8 +18 is a kind), also the key
constexpr uint32_t kActionKind = 18;
constexpr uint8_t kKindOwnPosition = 7;     // the player's own position is used instead of the context point

// The world record.
constexpr uint32_t kWorldCounter = 4;       // s32: the event ring's counter
constexpr uint32_t kWorldRing = 152;        // 512 entries of 28 bytes; x at +8
constexpr uint32_t kRingEntrySize = 28, kRingMask = 511, kRingX = 8;
constexpr uint32_t kWorldBall = 14488;      // word: the ball record (x at +8, z at +16)
constexpr uint32_t kBallX = 8, kBallZ = 16;

constexpr int32_t kMinLead = 2;             // events ahead of the counter, and the lowest index searched + 1
constexpr int32_t kCornerStepBack = 3;
constexpr float kBallWideMargin = 1.5f;
constexpr float kPitchHalfLength = 52.0f;
constexpr float kCornerCentreBand = 0x1.E47AE0p+1f;  // 3.785 (0x40723D70)
constexpr float kRaisedHeight = 0x1.6CCCCCp+1f;      // 2.85 (0x40366666)
constexpr float kAheadDistance = 0x1.333332p-1f;     // 0.6 (0x3F199999)
constexpr float kWideBallZ = 0x1.233332p+3f;         // 9.1 (0x41119999)
constexpr float kBallZScale = 52.5f;
constexpr float kWideBallLimit = 0x1.BB645Ap+0f;     // 1.732 (0x3FDDB22D)
constexpr float kTargetCentreBand = 6.5f;
constexpr uint32_t kClassifyFlags = 0x60;

// Whether the events approach the point ahead of the player (the closest event is searched): the ball is in a corner
// zone, out wide (|z| > 9.1), or |z| / 52.5 - |x| is below 1.732; otherwise when the z the search starts from lies
// on the same side of the ball's z as of the event's.
bool events_approach(MatchContext ctx, bool inCornerZone, float fromZ, float eventZ) {
    if (inCornerZone) return true;
    if (std::fabs(load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallZ)) > kWideBallZ) return true;
    const float scaledZ = std::fabs(load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallZ)) / kBallZScale;
    if (kWideBallLimit > scaledZ - std::fabs(load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallX)))
        return true;
    const float ballZ = load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallZ);
    return fromZ > ballZ ? fromZ > eventZ : eventZ > fromZ;
}

}  // namespace

int32_t follow_event_point_step(uint32_t step, ContextPointer context) {
    SavedMacl savedMacl;   // the original pushes MACL around its multiplication
    GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t player = load<uint32_t>(step + kStepPlayer);

    const auto planned = [&] { return static_cast<int32_t>(load<uint16_t>(step + kStepPlanned)); };
    const uint32_t lead = static_cast<uint32_t>(planned()) - load<uint32_t>(ctx.world() + kWorldCounter);
    if (!(static_cast<int32_t>(lead) >= kMinLead)) return 0;
    const float ballX = std::fabs(load<float>(load<uint32_t>(ctx.world() + kWorldBall) + kBallX));
    if (ballX > std::fabs(load<float>(player + kPlayerX)) + kBallWideMargin) return 0;

    // An event on the pitch to start from.
    int32_t index = planned();
    const uint32_t ball = load<uint32_t>(ctx.world() + kWorldBall);
    const bool inCornerZone =
        call_game<int32_t>(kInCornerZone, load<float>(ball + kBallX), load<float>(ball + kBallZ)) != 0;
    bool found = false;
    if (inCornerZone) {
        call_game(kEventXz, ctx.world(), static_cast<uint32_t>(index), frame[kEventX], frame[kEventZ]);
        if (kCornerCentreBand > std::fabs(load<float>(frame[kEventZ]))) {
            index = planned() - kCornerStepBack;
            found = true;
        }
    } else {
        while (index > kMinLead) {
            --index;
            const uint32_t slot = static_cast<uint32_t>(index) & kRingMask;
            const uint32_t entry = ctx.world() + kWorldRing + multiply_32(kRingEntrySize, slot);
            if (kPitchHalfLength > std::fabs(load<float>(entry + kRingX))) {
                found = true;
                break;
            }
        }
    }
    if (!found) return 0;

    const auto read_event = [&](int32_t at) {
        const PushedWords pushed{frame[kEventZ]};
        call_game(kEventXyz, ctx.world(), static_cast<uint32_t>(at), frame[kEventX], frame[kEventY]);
    };
    const auto raised = [&] { return load<float>(frame[kEventY]) > kRaisedHeight; };
    read_event(index);
    found = false;
    if (raised()) {
        found = true;
    } else {
        const uint32_t ai = load<uint32_t>(step + kStepAi);
        float fromX, fromZ;
        if (call_game<int32_t>(kActionCodeAtLeast71, step) != 0 ||
            load<uint8_t>(load<uint32_t>(ai + kAiAction) + kActionKind) == kKindOwnPosition) {
            fromX = load<float>(player + kPlayerX);
            fromZ = load<float>(player + kPlayerZ);
        } else {
            call_game(kCopyContextPoint, frame[kContextX], ai + kAiAction, player, 0u);
            fromX = load<float>(frame[kContextX]);
            fromZ = load<float>(frame[kContextZ]);
        }
        call_game(kOffsetByAngle, step, frame[kAheadX], frame[kAheadZ], fromX, fromZ, kAheadDistance);
        const auto distance_squared = [&] {
            const float dx = load<float>(frame[kAheadX]) - load<float>(frame[kEventX]);
            const float dz = load<float>(frame[kAheadZ]) - load<float>(frame[kEventZ]);
            return planar_length_squared(dx, dz);
        };

        if (events_approach(ctx, inCornerZone, fromZ, load<float>(frame[kEventZ]))) {
            float closest = distance_squared();
            while (index > kMinLead && index > 0) {
                read_event(--index);
                const float squared = distance_squared();
                if (squared > closest || raised()) {
                    read_event(++index);
                    found = true;
                    break;
                }
                closest = squared;
            }
        } else {
            while (index > kMinLead && index > 0) {
                read_event(index);
                const float eventX = load<float>(frame[kEventX]);
                if (0.0f > eventX ? eventX > load<float>(frame[kAheadX]) : load<float>(frame[kAheadX]) > eventX)
                    found = true;
                if (raised()) found = true;
                if (found) {
                    ++index;
                    break;
                }
                --index;
            }
        }
    }
    if (!found) return 0;

    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
    const uint32_t flags =
        call_game<uint32_t>(kClassifyPoint, team, load<float>(frame[kEventX]), load<float>(frame[kEventZ]));
    if ((flags & kClassifyFlags) == 0) return 0;
    if (std::fabs(load<float>(frame[kEventZ])) > kTargetCentreBand) return 0;
    store<int32_t>(step + kStepTarget, index);
    call_game(kRefreshTarget, step);
    call_game(kStoreSpeedLevel, step);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3230, ai_follow_event_point_step, game::player::follow_event_point_step)
