// Ball position helpers: a point at a polar offset stored into the ball's entry record, tests of the ball's owner and
// of a target, and the reset after a take.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "math/functions.h"
#include "player/ball/functions.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBallEntry = 132;             // u8 in the ball record: index of its 44-byte entry
constexpr uint32_t kBallEntrySize = 44;

// The entry of the ball record: 44-byte entries follow the record, the byte at +132 selects one.
uint32_t entry_of(uint32_t ball) { return ball + kBallEntrySize * load<uint8_t>(ball + kBallEntry); }

}  // namespace

// Stores the point (baseA, baseB) moved by `radius` at the 16-bit `angle` into the first two floats of the ball's
// entry.
void ball_store_predicted_pos(uint32_t ball, uint32_t angle, float radius, float baseA, float baseB) {
    const uint32_t entry = entry_of(ball);
    float a = 0.0f, b = 0.0f;
    call::math_polar_offset16(angle, a, b, baseA,
                    baseB, radius);
    store<float>(entry, a);
    store<float>(entry + 4, b);
}

// The same, centred on the world's reference point (the position record the world keeps at +14488: floats +8 and +16).
void polar_point_around_world_ref(uint32_t ball, uint32_t angle, float radius, ContextPointer context) {
    constexpr uint32_t kWorldRecord = 14488;
    constexpr uint32_t kRecordX = 8, kRecordZ = 16;
    const MatchContext ctx(context);
    const uint32_t entry = entry_of(ball);
    const uint32_t world = ctx.world();
    const uint32_t record = load<uint32_t>(world + kWorldRecord);
    const float baseA = load<float>(record + kRecordX);
    const float baseB = load<float>(record + kRecordZ);
    float a = 0.0f, b = 0.0f;
    call::math_polar_offset16(angle, a, b, baseA, baseB, radius);
    store<float>(entry, a);
    store<float>(entry + 4, b);
}

// True when the ball's entry float at +8 reaches 8 and the ball's owner pointer (+136) is one of six known game
// records (0x0C135AE4 plus 0, 96, 192, 288, 576 or 672).
int32_t ball_owner_is_known(uint32_t ball) {
    constexpr uint32_t kEntryReach = 8, kBallOwner = 136;
    constexpr float kReachLimit = 8.0f;
    constexpr uint32_t kRecordBase = 0x0C135AE4;
    constexpr uint32_t kOffsets[] = {0, 96, 192, 288, 576, 672};
    if (kReachLimit > load<float>(entry_of(ball) + kEntryReach)) return 0;
    const uint32_t owner = load<uint32_t>(ball + kBallOwner);
    for (const uint32_t offset : kOffsets) {
        if (owner == kRecordBase + offset) return 1;
    }
    return 0;
}

// True when `player` (a record whose 16-bit id is at +68) is a valid target for the ball: its id is none of 907, 908,
// 191, 233, the ball's entry has the kind 8 (byte +37) and the ball's 16-bit word at +148 is less than 4095 away from
// the
// 16-bit word at +6 of the world's reference record.
int32_t is_valid_ball_target(uint32_t ball, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerId = 68, kEntryKind = 37, kBallAngle = 148;
    constexpr uint32_t kWorldRecord = 14488, kRecordAngle = 6;
    constexpr uint32_t kExcludedIds[] = {907, 908, 191, 233};
    constexpr uint32_t kKindSelected = 8;
    constexpr uint32_t kAngleLimit = 4095;
    const MatchContext ctx(context);
    const uint32_t id = static_cast<uint16_t>(load<int16_t>(player + kPlayerId));
    for (const uint32_t excluded : kExcludedIds) {
        if (id == excluded) return 0;
    }
    if (load<uint8_t>(entry_of(ball) + kEntryKind) != kKindSelected) return 0;
    const uint32_t record = load<uint32_t>(ctx.world() + kWorldRecord);
    const uint32_t ballAngle = static_cast<uint32_t>(load<int16_t>(ball + kBallAngle));
    const uint32_t recordAngle = static_cast<uint32_t>(load<int16_t>(record + kRecordAngle));
    const int32_t difference = static_cast<int16_t>(ballAngle - recordAngle);
    const uint32_t magnitude = static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    return magnitude >= kAngleLimit ? 0 : 1;
}

// Resets the ball record `ball` after player `player` took it: clears or sets its bookkeeping words (+276, +168, +160,
// +284, +220 from the owner's word +52, +172 counted up, +288 cleared), voids the team's pending slot (+952 = -2) and
// the
// owner's flag bytes +753/+754. When the ball's reference (+136) is one of the two known records and the player's
// side (word +24 bit 1) agrees with the sign of the heading difference to the owner's word +680, the ball takes that
// heading and is moved through player_polar_point_around_world_ref with the entry's radius; byte +127 is set to -2.
void reset_ball_after_take(uint32_t ball, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerSide = 14, kPlayerOwner = 3328, kPlayerFlags = 24;
    constexpr uint32_t kTeamPending = 952;
    constexpr uint32_t kBallA = 276, kBallB = 168, kBallC = 160, kBallD = 284, kBallOwnerWord = 220, kBallE = 288,
                       kBallCount = 172;
    constexpr uint32_t kOwnerWord = 52, kOwnerFlagA = 753, kOwnerFlagB = 754, kOwnerHeading = 680;
    constexpr uint32_t kBallRef = 136, kBallHeading = 148, kBallRadius = 8, kBallAfterByte = 39;
    constexpr uint32_t kBallTail = 88;  // the sub-record at +88 with the radius float (+8) and a byte (+39)
    constexpr uint32_t kRefA = 0x0C1367A4, kRefB = 0x0C136984;
    constexpr int32_t kNoSlot = -2;

    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
    store<uint32_t>(team + kTeamPending, static_cast<uint32_t>(kNoSlot));
    store<uint32_t>(ball + kBallA, 0);
    store<uint32_t>(ball + kBallB, 1);
    store<uint32_t>(ball + kBallC, 0);
    store<uint32_t>(ball + kBallD, 1);
    store<uint32_t>(ball + kBallOwnerWord, load<uint32_t>(load<uint32_t>(player + kPlayerOwner) + kOwnerWord));
    store<uint8_t>(ball + kBallE, 0);
    store<uint8_t>(ball + kBallCount, static_cast<uint8_t>(load<int8_t>(ball + kBallCount) + 1));
    store<uint8_t>(load<uint32_t>(player + kPlayerOwner) + kOwnerFlagA, 0);
    store<uint8_t>(load<uint32_t>(player + kPlayerOwner) + kOwnerFlagB, 0);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const uint32_t ref = load<uint32_t>(ball + kBallRef);
    if (ref != kRefA && ref != kRefB) return;

    const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ball + kBallHeading)) -
                                                    static_cast<uint32_t>(load<int16_t>(owner + kOwnerHeading)));
    const int32_t direction = difference >= 0 ? 1 : -1;
    const uint32_t sideBit = (load<uint32_t>(player + kPlayerFlags) >> 1) & 1;
    const bool act = sideBit != 0 ? direction > 0 : direction < 0;
    if (!act) return;
    store<uint32_t>(ball + kBallHeading, load<uint32_t>(owner + kOwnerHeading));
    call::player_polar_point_around_world_ref(ball, load<uint32_t>(ball + kBallHeading),
                                              load<float>(ball + kBallTail + kBallRadius));
    store<int8_t>(ball + kBallTail + kBallAfterByte, kNoSlot);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B0C74, ball_store_predicted_pos, game::player::ball_store_predicted_pos)
VS2_GAME_FUNCTION(0x0C0B0CE4, player_polar_point_around_world_ref, game::player::polar_point_around_world_ref)
VS2_GAME_FUNCTION(0x0C0B192A, player_ball_owner_is_known, game::player::ball_owner_is_known)
VS2_GAME_FUNCTION(0x0C0B1F12, player_is_valid_ball_target, game::player::is_valid_ball_target)
VS2_GAME_FUNCTION(0x0C0B1CCC, player_reset_ball_after_take, game::player::reset_ball_after_take)
