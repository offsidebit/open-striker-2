// Ball position helpers: a point at a polar offset stored into the ball's entry record, a near-zone check and a zone
// membership test.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;  // math_polar_offset16(angle, &outA, &outB, baseA, baseB, radius)
constexpr uint32_t kBallEntry = 132;             // u8 in the ball record: index of its 44-byte entry
constexpr uint32_t kBallEntrySize = 44;
constexpr uint32_t kFrameBytes = 36;             // saved register, return address, MACL and six local words

// The entry of the ball record: 44-byte entries follow the record, the byte at +132 selects one.
uint32_t entry_of(uint32_t ball) { return ball + kBallEntrySize * load<uint8_t>(ball + kBallEntry); }

}  // namespace

// Stores the point (baseA, baseB) moved by `radius` at the 16-bit `angle` into the first two floats of the ball's
// entry.
void ball_store_predicted_pos(uint32_t ball, uint32_t angle, float radius, float baseA, float baseB) {
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    store<float>(frame[8], radius);
    store<float>(frame[12], baseA);
    store<float>(frame[16], baseB);
    store<uint32_t>(frame[20], angle);
    const uint32_t entry = entry_of(ball);
    call_game<void>(kPolarOffset16, load<uint32_t>(frame[20]), frame[0], frame[4], load<float>(frame[12]),
                    load<float>(frame[16]), load<float>(frame[8]));
    store<float>(entry, load<float>(frame[0]));
    store<float>(entry + 4, load<float>(frame[4]));
}

// The same, centred on the world's reference point (the position record the world keeps at +14488: floats +8 and +16).
void polar_point_around_world_ref(uint32_t ball, uint32_t angle, float radius, ContextPointer context) {
    constexpr uint32_t kWorldRecord = 14488;
    constexpr uint32_t kRecordX = 8, kRecordZ = 16;
    const SavedMacl savedMacl;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[16], angle);
    store<float>(frame[12], radius);
    const uint32_t entry = entry_of(ball);
    const uint32_t world = ctx.world();
    store<uint32_t>(frame[8], world);
    const uint32_t record = load<uint32_t>(world + kWorldRecord);
    store<uint32_t>(frame[20], record);
    const float baseA = load<float>(record + kRecordX);
    const float baseB = load<float>(record + kRecordZ);
    call_game<void>(kPolarOffset16, load<uint32_t>(frame[16]), frame[0], frame[4], baseA, baseB, radius);
    store<float>(entry, load<float>(frame[0]));
    store<float>(entry + 4, load<float>(frame[4]));
}

// True when the ball's entry float at +8 reaches 8 and the ball's owner pointer (+136) is one of six known game
// records (0x0C135AE4 plus 0, 96, 192, 288, 576 or 672).
int32_t ball_owner_is_known(uint32_t ball) {
    constexpr uint32_t kEntryReach = 8, kBallOwner = 136;
    constexpr float kReachLimit = 8.0f;
    constexpr uint32_t kRecordBase = 0x0C135AE4;
    constexpr uint32_t kOffsets[] = {0, 96, 192, 288, 576, 672};
    const SavedMacl savedMacl;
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
    const SavedMacl savedMacl;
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

// The player record the frame check works with: normally the active player (or the one a context record names when
// the match state's flag is set or mode 9 applies); when the ball's byte +204 is 31 and that player's target is a
// record whose id is 629 and whose float +1184 exceeds 150, that target instead.
uint32_t frame_check_target(uint32_t ball, ContextPointer context) {
    constexpr uint32_t kFlagWord = 0x0C2E677C;
    constexpr uint32_t kCtxModeRecord = 52, kModeValue = 16, kCtxLookup = 24;
    constexpr uint32_t kLookupSide = 8, kLookupSlot = 9, kTeamSlot = 792, kStateActive = 176;
    constexpr uint32_t kBallPhase = 204, kPhaseSelected = 31;
    constexpr uint32_t kPlayerOwner = 3328, kOwnerTarget = 500, kPlayerId = 68, kPlayerReach = 1184;
    constexpr int32_t kModeKick = 9;
    constexpr uint32_t kTargetId = 629;
    constexpr uint32_t kRowStride = 44;
    const float kReachLimit = 150.0f;
    const SavedMacl savedMacl;
    const MatchContext ctx(context);
    const int32_t mode = load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeValue);
    const uint32_t flag = load<uint32_t>(kFlagWord);
    const auto by_lookup_slot = [&]() {
        // The word at a 44-byte stride from the player table, indexed by byte +9 of the lookup record.
        const uint32_t lookup = load<uint32_t>(context.address + kCtxLookup);
        return load<uint32_t>(context.address + 196 + kRowStride * load<uint8_t>(lookup + kLookupSlot));
    };
    uint32_t player;
    if (mode == kModeKick) {
        if (flag != 0) {
            player = by_lookup_slot();
        } else {
            const uint32_t lookup = load<uint32_t>(context.address + kCtxLookup);
            const uint32_t team = ctx.team(load<uint8_t>(lookup + kLookupSide));
            player = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamSlot)));
        }
    } else if (flag == 0) {
        player = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateActive)));
    } else {
        player = by_lookup_slot();
    }
    if (load<uint8_t>(ball + kBallPhase) == kPhaseSelected) {
        const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
        const uint32_t target = ctx.player(static_cast<int32_t>(load<uint32_t>(owner + kOwnerTarget)));
        if (static_cast<uint16_t>(load<int16_t>(target + kPlayerId)) == kTargetId) {
            if (load<float>(target + kPlayerReach) > kReachLimit) player = target;
        }
    }
    return player;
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
    constexpr uint32_t kMoveBall = 0x0C0B0CE4;    // polar_point_around_world_ref(ball, angle, radius)
    constexpr uint32_t kSavedBytes = 16;          // two saved registers, return address and one local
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
    const GuestFrame frame(kSavedBytes);
    call_game<void>(kMoveBall, ball, load<uint32_t>(ball + kBallHeading), load<float>(ball + kBallTail + kBallRadius));
    store<int8_t>(ball + kBallTail + kBallAfterByte, kNoSlot);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B0C74, ball_store_predicted_pos, game::player::ball_store_predicted_pos)
VS2_GAME_FUNCTION(0x0C0B0CE4, player_polar_point_around_world_ref, game::player::polar_point_around_world_ref)
VS2_GAME_FUNCTION(0x0C0B192A, player_ball_owner_is_known, game::player::ball_owner_is_known)
VS2_GAME_FUNCTION(0x0C0B1F12, player_is_valid_ball_target, game::player::is_valid_ball_target)
VS2_GAME_FUNCTION(0x0C0BAA86, player_frame_check_target, game::player::frame_check_target)
VS2_GAME_FUNCTION(0x0C0B1CCC, player_reset_ball_after_take, game::player::reset_ball_after_take)
