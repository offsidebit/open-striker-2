// A per-frame check of a ball AI record's current entry against the lane from the ball to the entry's point. The
// entry's ball action class (ball_classify_action_b of the player's side and its AI record's +52 word) selects one
// of two cases:
//  - any class but 2: with the ball within 24 of the entry's point and the point within 34 of the centre line, a low
//    entry speed is raised by 40% (once, while +252 is clear); otherwise a team member in the lane picks one of two
//    action descriptors by the AI record's mode byte;
//  - class 2: for an entry naming a player (both of whose objects qualify), a team member in a wider lane makes the
//    record aim at a polar point around the ball, turned when that member faces away.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClassifyAction = 0x0C0B1EDE;  // ball_classify_action_b(side, word) -> class 0, 1 or 2
constexpr uint32_t kBallDistance = 0x0C0B13A8;    // ball_dist_to_point(record) -> float
constexpr uint32_t kNearestInLane = 0x0C0E1936;   // player_nearest_in_lane(side, 1, x0, z0, x1, z1, margin, factor): -2 = none
constexpr uint32_t kBallHeading = 0x0C0B140C;     // ball_entry_heading(record): heading from the ball to the target
constexpr uint32_t kPolarPoint = 0x0C0B0CE4;      // player_polar_point_around_world_ref(record, heading, radius)

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;  // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kAction = 136;      // word: pointer to the current action descriptor
constexpr uint32_t kLane = 236;        // byte: 2 after a team member was found in the lane, 1 after aiming
constexpr uint32_t kBoostDone = 252;   // word: non-zero once the speed boost was given
constexpr uint32_t kBoosted = 316;     // word: set to 1 with the boost

// Entry of the ball AI record.
constexpr uint32_t kEntryX = 0, kEntryZ = 4;  // floats: the target point
constexpr uint32_t kEntrySpeed = 8;           // float
constexpr uint32_t kEntryPlayer = 39;         // s8: index of the player the entry is about, -2 for none

// Player records and their AI records.
constexpr uint32_t kPlayerSide = 14;     // s8
constexpr uint32_t kPlayerTeamSlot = 15; // s8: handed to the lane search
constexpr uint32_t kPlayerAi = 3328;     // word: AI record
constexpr uint32_t kPlayerHeading = 40;  // word
constexpr uint32_t kPlayerObject = 68;   // s16: index into the context's object array
constexpr uint32_t kAiClassWord = 52;    // word handed to the classifier
constexpr uint32_t kAiMode = 176;        // u8: 0 or 1 selects the first descriptor
constexpr uint32_t kAiHeading = 132;     // s16
constexpr uint32_t kAiObject = 838;      // u16: index into the context's object array
constexpr uint32_t kObjectType = 17;     // u8 of an object

// Match context and world.
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextObjects = 56;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kWorldBallNow = 14488;  // word: the ball's current sample (x at +8, z at +16)
constexpr uint32_t kSampleX = 8, kSampleZ = 16;

constexpr uint8_t kClassTwo = 2;
constexpr float kNearBall = 24.0f;
constexpr float kAcrossLimit = 34.0f;
constexpr float kLowSpeed = 15.0f;
constexpr float kSpeedBoost = 0x1.666666p+0f;  // game value 1.39999998
constexpr float kLaneMargin = 1.0f, kLaneFactor = 0x1.CCCCCCp+0f;  // game value 1.79999995
constexpr float kWideLaneMargin = 2.0f, kWideLaneFactor = 2.5f;
constexpr int32_t kNone = -2;
constexpr uint32_t kActionTable = 0x0C135AE4;
constexpr uint32_t kActionModeLow = 10464, kActionModeOther = 10368;  // descriptor offsets
constexpr uint8_t kObjectTypeExcluded = 23, kAiObjectTypeExcluded = 1;
constexpr uint32_t kTurnedAway = 1456;  // heading added when the member faces away

}  // namespace

// ball_check_entry_lane (see the file comment).
void check_entry_lane(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kLocalSample = 0, kLocalWorldB = 4, kLocalWorldA = 8;
    const SavedMacl savedMacl;
    GuestFrame frame(40);  // five saved registers, return address, MACL and three locals
    const uint32_t entry = record + kEntrySize * load<uint8_t>(record + kEntryIndex);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint8_t actionClass = call_game<uint8_t>(kClassifyAction, side, load<uint32_t>(ai + kAiClassWord));
    const auto nearest_in_lane = [&](uint32_t worldLocal, float margin, float factor) {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        store<uint32_t>(frame[worldLocal], world);
        const uint32_t sample = load<uint32_t>(world + kWorldBallNow);
        store<uint32_t>(frame[kLocalSample], sample);
        return call_game<int32_t>(kNearestInLane, static_cast<int32_t>(load<int8_t>(player + kPlayerTeamSlot)), 1,
                                  load<float>(sample + kSampleX), load<float>(sample + kSampleZ),
                                  load<float>(entry + kEntryX), load<float>(entry + kEntryZ), margin, factor);
    };

    if (actionClass != kClassTwo) {
        if (call_game<float>(kBallDistance, record) > kNearBall) return;
        if (std::fabs(load<float>(entry + kEntryZ)) > kAcrossLimit) return;
        if (load<uint32_t>(record + kBoostDone) == 0 && kLowSpeed > load<float>(entry + kEntrySpeed)) {
            store<float>(entry + kEntrySpeed, load<float>(entry + kEntrySpeed) * kSpeedBoost);
            store<uint32_t>(record + kBoosted, 1);
            return;
        }
        if (nearest_in_lane(kLocalWorldA, kLaneMargin, kLaneFactor) == kNone) return;
        const uint8_t mode = load<uint8_t>(ai + kAiMode);
        store<uint8_t>(record + kLane, 2);
        const uint32_t offset = (mode == 0 || mode == 1) ? kActionModeLow : kActionModeOther;
        store<uint32_t>(record + kAction, kActionTable + offset);
        return;
    }

    const int32_t named = load<int8_t>(entry + kEntryPlayer);
    if (named == kNone) return;
    const uint32_t namedPlayer = load<uint32_t>(context.address + kContextPlayers + 4 * named);
    const uint32_t objects = load<uint32_t>(context.address + kContextObjects);
    const uint32_t namedAi = load<uint32_t>(namedPlayer + kPlayerAi);
    const uint32_t aiObject = load<uint32_t>(objects + 4 * load<uint16_t>(namedAi + kAiObject));
    const uint32_t playerObject = load<uint32_t>(objects + 4 * load<int16_t>(namedPlayer + kPlayerObject));
    if (load<uint8_t>(playerObject + kObjectType) == kObjectTypeExcluded) return;
    if (load<uint8_t>(aiObject + kObjectType) == kAiObjectTypeExcluded) return;
    const int32_t member = nearest_in_lane(kLocalWorldB, kWideLaneMargin, kWideLaneFactor);
    if (member == kNone) return;
    const uint32_t memberPlayer = load<uint32_t>(context.address + kContextPlayers + 4 * member);
    store<uint32_t>(frame[kLocalSample], load<uint32_t>(memberPlayer + kPlayerAi));
    uint32_t heading = call_game<uint32_t>(kBallHeading, record);
    const float distance = call_game<float>(kBallDistance, record);
    const int32_t memberAiHeading = load<int16_t>(load<uint32_t>(frame[kLocalSample]) + kAiHeading);
    const int32_t facing = static_cast<int16_t>(load<uint32_t>(memberPlayer + kPlayerHeading) -
                                                static_cast<uint32_t>(memberAiHeading));
    heading += (facing < 0 ? 1u : 0u) * kTurnedAway;
    call_game<void>(kPolarPoint, record, heading, distance);
    store<uint8_t>(record + kLane, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B0A8C, ball_check_entry_lane, game::player::check_entry_lane)
