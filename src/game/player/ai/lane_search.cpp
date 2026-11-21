// Searching the lanes of a lane table for a team-mate: each lane (a 24-byte entry) has a direction per side (+0, +4,
// binary angles), a distance band (+8 .. +12) and a lateral tolerance that grows linearly from +16 at the near end
// to +20 at the far end. A team-mate qualifies when his distance from the player lies strictly inside the band and
// he stands within the tolerance of the point at that distance along the lane. The lanes to try are listed as
// two-byte entries at 0C2C0308 (lane index in the first byte), ended by 200. Called by the AI action step at
// 0C07DF98; the context (r14) is the match context.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPositionCheck = 0x0C07E58C;    // sub_0c07e58c(player, level) -> non-zero when ruled out
constexpr uint32_t kAiAngle = 0x0C0E4EEC;          // player_get_angle16_biased(ai record) -> angle

constexpr uint32_t kLaneList = 0x0C2C0308;         // two-byte entries, the first byte a lane index
constexpr uint8_t kLaneListEnd = 200;
constexpr uint32_t kLaneBytes = 24;
constexpr uint32_t kLaneDirectionSide0 = 0, kLaneDirectionSide1 = 4;   // words
constexpr uint32_t kLaneNear = 8, kLaneFar = 12;                       // floats: the distance band
constexpr uint32_t kLaneToleranceNear = 16, kLaneToleranceFar = 20;    // floats

constexpr uint32_t kContextControls = 76;          // control record per side index
constexpr uint32_t kContextPlayers = 196;          // player record per player index
constexpr uint32_t kControlFirst = 8, kControlLast = 44;   // words: the side's player index range

constexpr uint32_t kPlayerIndex = 13;              // s8
constexpr uint32_t kPlayerSide = 14;               // s8: control index, also picks the lane direction
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;

constexpr uint32_t kStateLevelBase = 1;            // u8 of the AI state
constexpr uint32_t kStateFoundIndex = 2;           // byte: the team-mate's player index (his +12)
constexpr uint32_t kStateFoundAngle = 28;          // word: angle from the team-mate's AI record
constexpr uint32_t kStateLevelBias = 46;           // s8 of the AI state
constexpr uint32_t kMateIndex = 12;                // s8 of the team-mate

constexpr float kMinSquare = 0x1.AD7F28p-24f;      // 9.99999941e-08 (0x33D6BF94): below it the distance is 0

float distance(float dx, float dz) {
    const float zz = dz * dz;
    const float square = dx * dx + zz;
    return kMinSquare > square ? 0.0f : std::sqrt(square);
}

}  // namespace

// sub_0c07e326 @0C07E326: 1 with the first qualifying team-mate (not the player himself, and passing
// sub_0c07e58c with the state's level as a float) stored in the state (+2 his index, +28 his AI angle), else 0.
// Lane loop counter, the control record, the lane direction and the tolerance slope live in the original's frame
// and are re-read from it as it does.
int32_t ai_find_lane_mate(uint32_t state, uint32_t player, uint32_t /*unused*/, uint32_t lanes,
                          ContextPointer context) {
    const uint32_t ctx = context.address;
    // Six saved registers, four saved floats, the return address and 24 bytes of locals.
    GuestFrame frame(68);
    const uint32_t sinSlot = frame[0], cosSlot = frame[4], controlSlot = frame[8], counterSlot = frame[12];
    const uint32_t slopeSlot = frame[16], lanesSlot = frame[20];

    uint32_t listEntry = kLaneList;
    store<uint32_t>(lanesSlot, lanes);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    store<uint32_t>(controlSlot, load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side)));
    store<uint8_t>(counterSlot, 0);

    for (;;) {
        const uint32_t counter = load<uint8_t>(counterSlot);
        if (load<uint8_t>(kLaneList + 2 * counter) == kLaneListEnd) return 0;

        const uint32_t lane = load<uint32_t>(lanesSlot) + kLaneBytes * load<uint8_t>(listEntry);
        const float near = load<float>(lane + kLaneNear);
        const float far = load<float>(lane + kLaneFar);
        const float toleranceNear = load<float>(lane + kLaneToleranceNear);
        const float toleranceRise = load<float>(lane + kLaneToleranceFar) - toleranceNear;
        const uint32_t direction = load<int8_t>(player + kPlayerSide) == 0 ? load<uint32_t>(lane + kLaneDirectionSide0)
                                                                          : load<uint32_t>(lane + kLaneDirectionSide1);
        const float slope = toleranceRise / (far - near);
        const math::SineCosine unit = math::fsca_sin_cos(direction);
        store<float>(slopeSlot, slope);
        store<float>(sinSlot, unit.sin);
        store<float>(cosSlot, unit.cos);

        for (int32_t mate = load<int32_t>(load<uint32_t>(controlSlot) + kControlFirst);
             !(mate > load<int32_t>(load<uint32_t>(controlSlot) + kControlLast)); ++mate) {
            if (load<int8_t>(player + kPlayerIndex) == mate) continue;
            const uint32_t other = load<uint32_t>(ctx + kContextPlayers + 4 * static_cast<uint32_t>(mate));
            const uint32_t otherAi = load<uint32_t>(other + kPlayerAi);
            const float dx = load<float>(player + kPlayerX) - load<float>(other + kPlayerX);
            const float dz = load<float>(player + kPlayerZ) - load<float>(other + kPlayerZ);
            const float reach = distance(dx, dz);
            if (!(reach > near) || !(far > reach)) continue;

            const float pointX = reach * load<float>(sinSlot) + load<float>(player + kPlayerX);
            const float pointZ = reach * load<float>(cosSlot) + load<float>(player + kPlayerZ);
            const float offX = pointX - load<float>(other + kPlayerX);
            const float offZ = pointZ - load<float>(other + kPlayerZ);
            const float off = distance(offX, offZ);
            const float tolerance = load<float>(slopeSlot) * (reach - near) + toleranceNear;
            if (off > tolerance) continue;

            const int32_t level = static_cast<int32_t>(load<uint8_t>(state + kStateLevelBase)) +
                                  load<int8_t>(state + kStateLevelBias);
            if (call_game<int32_t>(kPositionCheck, other, static_cast<float>(level) * 1.0f) != 0) continue;
            store<uint32_t>(state + kStateFoundAngle, static_cast<uint16_t>(call_game<uint32_t>(kAiAngle, otherAi)));
            store<uint8_t>(state + kStateFoundIndex, static_cast<uint8_t>(load<int8_t>(other + kMateIndex)));
            return 1;
        }
        listEntry += 2;
        store<uint8_t>(counterSlot, static_cast<uint8_t>(load<uint8_t>(counterSlot) + 1));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07E326, ai_find_lane_mate, game::player::ai_find_lane_mate)
