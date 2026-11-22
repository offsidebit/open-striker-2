// A set-piece kind of match event (the event record, the context's word +0x18 - see setup.cpp for the other event
// handlers): its setup, and the points it gives every player's AI record (direct point +0x1D0/+0x1D4, held point
// +0x1C8/+0x1CC). The event record holds the event's team record (+0), the team index (+8), the event's point
// (+28/+32), an angle (+60) and a distance (+92). The team's first named player (team word +0x318) gets the points
// along the angle, the second named player (+0x31C) a held point 15 units off at +-5 degrees. Players of the other
// team fall back to their AI's own point once their controller is reset. That the event is a set piece is suggested
// by the named takers and the fixed spots; it is not otherwise established.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset = 0x0C0E4EF8;      // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kUpdateStepScales = 0x0C0EFF76;  // player_update_step_scales(record, player)
constexpr uint32_t kControllerSetMode = 0x0C09CB96;  // (controller, mode)
constexpr uint32_t kControllerSeek = 0x0C0A4752;    // (controller)
constexpr uint32_t kControllerModeIdle = 11;

// Event record.
constexpr uint32_t kTeam = 8;                       // u8: index into MatchContext::team
constexpr uint32_t kSpotX = 28, kSpotZ = 32;        // floats
constexpr uint32_t kDirection = 60;                 // u16: binary angle
constexpr uint32_t kDistance = 92;                  // float

// Player record, team record and AI record.
constexpr uint32_t kSlot = 12, kTeamIndex = 14;     // s8
constexpr uint32_t kAiRecord = 3328;
constexpr uint32_t kFirstTaker = 792, kSecondTaker = 796;  // team words: slot numbers
constexpr uint32_t kAiBusy = 17;                    // s8
constexpr uint32_t kHeldX = 456, kHeldZ = 460, kDirectX = 464, kDirectZ = 468;
constexpr uint32_t kOwnX = 524, kOwnZ = 528;
constexpr uint32_t kCtxControllers = 84;            // context: inline array of controller pointers by team index
constexpr uint32_t kCtxTeams = 76;                  // context: inline array of team record pointers

}  // namespace

void player_set_piece_points(uint32_t piece, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;  // four registers, fr15, the return address and the point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    constexpr float kHeldDistance = 2.0f, kSecondDistance = 15.0f;
    const float kDegree = float_from_bits(0x43360B60);  // 182.044434: binary-angle units per degree
    constexpr int32_t kSecondAngleDegrees = 5;

    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kAiRecord);
    const auto point_along = [&](uint32_t angle, float x, float z, float radius) {
        call_game<void>(kPolarOffset, angle, frame[kLocalX], frame[kLocalZ], x, z, radius);
    };
    const auto piece_team = [&]() { return ctx.team(load<uint8_t>(piece + kTeam)); };

    const auto slot_word = [player]() {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kSlot)));
    };
    const int32_t teamIndex = load<int8_t>(player + kTeamIndex);
    if (teamIndex != static_cast<int32_t>(load<uint8_t>(piece + kTeam))) {
        if (load<int8_t>(ai + kAiBusy) != 0) {
            call_game<void>(kUpdateStepScales, piece, player);
            return;
        }
        const uint32_t controllerIndex = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kTeamIndex)));
        const uint32_t controller = load<uint32_t>(context.address + kCtxControllers + 4 * controllerIndex);
        call_game<void>(kControllerSetMode, controller, kControllerModeIdle);
        call_game<void>(kControllerSeek, controller);
        store<float>(ai + kDirectX, load<float>(ai + kOwnX));
        store<float>(ai + kDirectZ, load<float>(ai + kOwnZ));
        store<float>(ai + kHeldX, load<float>(ai + kDirectX));
        store<float>(ai + kHeldZ, load<float>(ai + kDirectZ));
        return;
    }

    if (load<uint32_t>(piece_team() + kFirstTaker) == slot_word()) {
        point_along(load<uint16_t>(piece + kDirection), load<float>(piece + kSpotX), load<float>(piece + kSpotZ),
                    load<float>(piece + kDistance));
        store<float>(ai + kDirectX, load<float>(frame[kLocalX]));
        store<float>(ai + kDirectZ, load<float>(frame[kLocalZ]));
        point_along(load<uint16_t>(piece + kDirection), load<float>(piece + kSpotX), load<float>(piece + kSpotZ),
                    kHeldDistance);
        store<float>(ai + kHeldX, load<float>(frame[kLocalX]));
        store<float>(ai + kHeldZ, load<float>(frame[kLocalZ]));
        return;
    }

    call_game<void>(kUpdateStepScales, piece, player);
    if (load<uint32_t>(piece_team() + kSecondTaker) != slot_word()) return;
    // The second taker's held point is 5 degrees off the direction, to the side given by the spot's quadrant; his
    // direct point's x moves halfway towards it.
    const uint32_t direction = load<uint16_t>(piece + kDirection);
    const float x = load<float>(piece + kSpotX);
    const float z = load<float>(piece + kSpotZ);
    const int32_t degrees = 0.0f > x * z ? -kSecondAngleDegrees : kSecondAngleDegrees;
    const int32_t offset = op_ftrc(static_cast<float>(degrees) * kDegree);
    point_along((direction + static_cast<uint32_t>(offset)) & 0xFFFF, x, z, kSecondDistance);
    store<float>(ai + kHeldX, load<float>(frame[kLocalX]));
    store<float>(ai + kHeldZ, load<float>(frame[kLocalZ]));
    store<float>(ai + kDirectX, (load<float>(ai + kDirectX) + load<float>(frame[kLocalX])) / 2.0f);
}

// Sets up the event: the kind byte (+72) is 1 when the team flag +120 is set, the team's rank phase is 0 and a
// 30% roll succeeds, else 4; the spot (+28/+32) is the corner of a fixed rectangle (x +-47.29, z +-8.87) on the side
// of the ball's cached position; the direction (+60, copied to +62) points from the spot to the team's target
// (+752/+756) and, with team flag +120, kinds 3 and 4 turn it by a random -20..+20 degrees. Then every player of both
// teams gets his points (player_set_piece_points) and the follow-up updates run.
void player_set_piece_setup(uint32_t piece, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;  // six registers, fr13..fr15, the return address and four local words
    constexpr uint32_t kLocalPosX = 0, kLocalTeamOffset = 4, kLocalPosZ = 8, kLocalPosY = 12;
    constexpr uint32_t kRankPhase = 0x0C07EF50;      // ai_slot_rank_phase(team) -> byte
    constexpr uint32_t kRandom = 0x0C10AA1C;         // rand_float_abs() -> 0..1
    constexpr uint32_t kCachedPos = 0x0C073564;      // obj_get_cached_pos_39a4(world, &x, &y, &z)
    constexpr uint32_t kStorePos = 0x0C0F25F8;       // player_store_pos_xy(piece, x, z)
    constexpr uint32_t kSetFixedPair = 0x0C0F0AAC;   // util_set_fixed_pair_40_degrees(piece)
    constexpr uint32_t kSyncSlotRefs = 0x0C0F130C;   // team_sync_slot_refs(piece)
    constexpr uint32_t kSyncFromInput = 0x0C0F538A;  // player_sync_from_input(piece)
    constexpr uint32_t kFollowUpA = 0x0C0F1BFC, kFollowUpB = 0x0C0F518A;
    constexpr uint32_t kPointsForPlayer = 0x0C0EFDF0;  // player_set_piece_points(piece, player)
    // Event record fields beyond those above.
    constexpr uint32_t kPieceTeamRecord = 0;          // word: the team record
    constexpr uint32_t kPieceState = 10;             // byte
    constexpr uint32_t kPieceTaker = 24;             // s8: copied to the team's second taker
    constexpr uint32_t kPieceDirectionCopy = 62;     // s16
    constexpr uint32_t kPieceKind = 72;              // byte
    constexpr uint32_t kPieceWord76 = 76;
    // Team record.
    constexpr uint32_t kTeamFlag = 120;              // word
    constexpr uint32_t kTeamTargetX = 752, kTeamTargetZ = 756;
    constexpr uint32_t kTeamSlots = 4, kTeamSlotBytes = 44;  // eleven words: player indices
    constexpr int32_t kTeams = 2;
    const float kCornerX = float_from_bits(0x423D2712);  // 47.2881546
    const float kCornerZ = float_from_bits(0x410DF30D);  // 8.87183857
    const float kRollLimit = float_from_bits(0x3F333333);  // 0.7
    const float kDegree = float_from_bits(0x43360B60);  // 182.044434
    constexpr float kTurnDegrees = 20.0f;

    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t team = load<uint32_t>(piece + kPieceTeamRecord);
    store<uint8_t>(piece + kPieceState, 3);
    store<uint32_t>(piece + kPieceWord76, 0);
    store<float>(piece + kDistance, -2.5f);

    bool ranked = false;
    if (load<uint32_t>(team + kTeamFlag) == 1 &&
        static_cast<uint8_t>(call_game<int32_t>(kRankPhase, static_cast<int32_t>(load<int8_t>(piece + kTeam)))) == 0) {
        ranked = !(kRollLimit > call_game<float>(kRandom));
    }
    store<uint8_t>(piece + kPieceKind, ranked ? 1 : 4);

    call_game<void>(kCachedPos, ctx.world(), frame[kLocalPosX], frame[kLocalPosY], frame[kLocalPosZ]);
    const float spotZ = 0.0f > load<float>(frame[kLocalPosZ]) ? -kCornerZ : kCornerZ;
    const float spotX = 0.0f > load<float>(frame[kLocalPosX]) ? -kCornerX : kCornerX;
    call_game<void>(kStorePos, piece, spotX, spotZ);

    const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    const float dz = load<float>(team + kTeamTargetZ) - load<float>(piece + kSpotZ);
    const float dx = load<float>(team + kTeamTargetX) - load<float>(piece + kSpotX);
    const uint16_t direction = static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
    store<uint16_t>(piece + kPieceDirectionCopy, direction);
    store<uint16_t>(piece + kDirection, direction);

    if (load<uint32_t>(team + kTeamFlag) == 1) {
        const uint8_t kind = load<uint8_t>(piece + kPieceKind);
        if (kind == 3 || kind == 4) {
            float roll;
            {
                // The original keeps the direction's address pushed across the roll.
                const PushedWords saved{piece + kDirection};
                roll = call_game<float>(kRandom);
            }
            const float turn = kTurnDegrees * (roll * 2.0f + -1.0f) * kDegree;
            const int32_t angle = load<int16_t>(piece + kDirection) + op_ftrc(turn);
            store<uint16_t>(piece + kDirection, static_cast<uint16_t>(angle));
        }
    }

    call_game<void>(kSetFixedPair, piece);
    call_game<void>(kSyncSlotRefs, piece);
    for (int32_t side = 0; side < kTeams; ++side) {
        store<uint32_t>(frame[kLocalTeamOffset], 4 * static_cast<uint32_t>(side));
        for (uint32_t slot = 0; slot < kTeamSlotBytes; slot += 4) {
            const uint32_t teamOffset = load<uint32_t>(frame[kLocalTeamOffset]);
            const uint32_t sideTeam = load<uint32_t>(context.address + kCtxTeams + teamOffset);
            const uint32_t player = ctx.player(load<int32_t>(sideTeam + kTeamSlots + slot));
            call_game<void>(kPointsForPlayer, piece, player);
        }
    }
    call_game<void>(kSyncFromInput, piece);
    store<int32_t>(team + kSecondTaker, load<int8_t>(piece + kPieceTaker));
    call_game<void>(kFollowUpA, piece);
    call_game<void>(kFollowUpB, piece);
}

// Points of a second set-piece kind: as player_set_piece_points for the first named player; the second one stands
// 8 units from the event's point along player_clamp_angle_idx's angle (direct and held point alike); other players of
// the team get their motion scales. A player of the other team whose AI is busy runs his per-player entry of the
// event (+236 + 4 * controller byte) through player_action_record_event, or 0C0F263C with the event's point when the
// entry is -2.
void player_set_piece_points_second_kind(uint32_t piece, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // four registers, the return address and the point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    constexpr uint32_t kClampAngle = 0x0C0F23BA;        // player_clamp_angle_idx(event) -> angle
    constexpr uint32_t kMotionScales = 0x0C0F05A8;      // player_compute_motion_scales(event, player)
    constexpr uint32_t kRecordEvent = 0x0C0F2990;       // player_action_record_event(event, player, entry)
    constexpr uint32_t kEventFallback = 0x0C0F263C;     // (event, player, x, z)
    constexpr uint32_t kPieceEntries = 236;             // words by controller byte; -2 = none
    constexpr uint32_t kController = 13;                // player s8
    constexpr float kHeldDistance = 2.0f, kSecondDistance = 8.0f;

    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kAiRecord);
    const int32_t teamIndex = load<int8_t>(player + kTeamIndex);
    const uint32_t team = ctx.team(teamIndex);
    const auto point_along = [&](uint32_t angle, float radius) {
        call_game<void>(kPolarOffset, angle, frame[kLocalX], frame[kLocalZ], load<float>(piece + kSpotX),
                        load<float>(piece + kSpotZ), radius);
    };
    const auto copy_direct_to_held = [ai]() {
        store<float>(ai + kHeldX, load<float>(ai + kDirectX));
        store<float>(ai + kHeldZ, load<float>(ai + kDirectZ));
    };

    if (teamIndex == static_cast<int32_t>(load<uint8_t>(piece + kTeam))) {
        const uint32_t slot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kSlot)));
        if (load<uint32_t>(team + kFirstTaker) == slot) {
            point_along(load<uint16_t>(piece + kDirection), load<float>(piece + kDistance));
            store<float>(ai + kDirectX, load<float>(frame[kLocalX]));
            store<float>(ai + kDirectZ, load<float>(frame[kLocalZ]));
            point_along(load<uint16_t>(piece + kDirection), kHeldDistance);
            store<float>(ai + kHeldX, load<float>(frame[kLocalX]));
            store<float>(ai + kHeldZ, load<float>(frame[kLocalZ]));
        } else if (load<uint32_t>(team + kSecondTaker) == slot) {
            uint32_t angle;
            {
                // The original keeps the two point addresses pushed across this call.
                const PushedWords saved{frame[kLocalZ], frame[kLocalX]};
                angle = call_game<uint32_t>(kClampAngle, piece) & 0xFFFF;
            }
            point_along(angle, kSecondDistance);
            store<float>(ai + kDirectX, load<float>(frame[kLocalX]));
            store<float>(ai + kDirectZ, load<float>(frame[kLocalZ]));
            copy_direct_to_held();
        } else {
            call_game<void>(kMotionScales, piece, player);
        }
        return;
    }

    if (load<int8_t>(ai + kAiBusy) == 0) {
        const uint32_t controller =
            load<uint32_t>(context.address + kCtxControllers + 4 * static_cast<uint32_t>(teamIndex));
        call_game<void>(kControllerSetMode, controller, kControllerModeIdle);
        call_game<void>(kControllerSeek, controller);
        store<float>(ai + kDirectX, load<float>(ai + kOwnX));
        store<float>(ai + kDirectZ, load<float>(ai + kOwnZ));
        copy_direct_to_held();
        return;
    }
    const auto entry = [piece, player]() {
        const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kController)));
        return load<int32_t>(piece + kPieceEntries + 4 * index);
    };
    if (entry() != -2) {
        call_game<void>(kRecordEvent, piece, player, entry());
    } else {
        call_game<void>(kEventFallback, piece, player, load<float>(piece + kSpotX), load<float>(piece + kSpotZ));
    }
}

namespace {

// The game's clamp of a float to [low, high]: when `low` is above `high` the tests run the other way round.
float clamp_between(float value, float low, float high) {
    if (low > high) {
        if (high > value) return high;
        if (value > low) return low;
        return value;
    }
    if (low > value) return low;
    if (value > high) return high;
    return value;
}

}  // namespace

// Sets up a second set-piece kind: state 2, the kind byte (+72) 4 on a 40% roll when the team flag +120 is set, else
// 1, the three player bytes +11..+13 cleared to -2; the spot is the ball's cached x (clamped to +-52) on the
// touchline-side z of +-34.9, facing 0 or 32767 by side; the angle points from the spot to the team's target pushed
// 5 units along the team's +76. Every player of both teams then runs 0C0EF95C twice, around the bookkeeping that
// fills the player bytes +13 (0C0F1194) and +14 (player_action_find_target).
void player_set_piece_setup_second_kind(uint32_t piece, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 44;  // six registers, the return address and four local words
    constexpr uint32_t kLocalPosX = 0, kLocalTeamOffset = 4, kLocalPosZ = 8, kLocalPosY = 12;
    constexpr uint32_t kRandom = 0x0C10AA1C;         // rand_float_abs() -> 0..1
    constexpr uint32_t kCachedPos = 0x0C073564;      // obj_get_cached_pos_39a4(world, &x, &y, &z)
    constexpr uint32_t kStorePos = 0x0C0F25F8;       // player_store_pos_xy(piece, x, z)
    constexpr uint32_t kPrepare = 0x0C0F0CEE;        // (piece)
    constexpr uint32_t kPerPlayer = 0x0C0EF95C;      // (piece, player)
    constexpr uint32_t kSyncFlags = 0x0C0F5276;      // player_sync_flags(piece)
    constexpr uint32_t kPickFirst = 0x0C0F1194;      // (piece) -> byte for +13
    constexpr uint32_t kFindTarget = 0x0C0F1260;     // player_action_find_target(piece) -> byte for +14
    constexpr uint32_t kFollowUpA = 0x0C0F205E, kFollowUpB = 0x0C0F1BFC, kFollowUpC = 0x0C0F518A;
    constexpr uint32_t kPieceTeamRecord = 0;
    constexpr uint32_t kPieceState = 10;             // byte
    constexpr uint32_t kPieceByte11 = 11, kPiecePlayerA = 12, kPiecePlayerB = 13, kPiecePlayerC = 14;
    constexpr uint32_t kPieceFacing = 62;            // s16
    constexpr uint32_t kPieceKind = 72;              // byte
    constexpr uint32_t kPieceWord76 = 76;
    constexpr uint32_t kTeamFlag = 120;              // word
    constexpr uint32_t kTeamTargetX = 752, kTeamTargetZ = 756;
    constexpr uint32_t kTeamPush = 76;               // float: how far the target is pushed (times 5)
    constexpr uint32_t kTeamSlots = 4, kTeamSlotBytes = 44;
    constexpr int32_t kTeams = 2;
    constexpr int8_t kNoPlayer = -2;
    const float kRollLimit = float_from_bits(0x3ECCCCCC);   // 0.4, one ulp below 0.4f
    const float kHeight = float_from_bits(0x3E4CCCCC);      // 0.2, one ulp below 0.2f
    const float kTouchlineZ = float_from_bits(0x420B9999);  // 34.9, one ulp below 34.9f
    constexpr float kMaxX = 52.0f, kPushScale = 5.0f;
    constexpr uint16_t kFacingPositive = 32767, kFacingNegative = 0;

    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t team = load<uint32_t>(piece + kPieceTeamRecord);
    store<uint8_t>(piece + kPieceState, 2);
    store<uint32_t>(piece + kPieceWord76, 0);
    store<float>(piece + kDistance, kHeight);
    bool rolled = false;
    if (load<uint32_t>(team + kTeamFlag) == 1) rolled = kRollLimit > call_game<float>(kRandom);
    store<uint8_t>(piece + kPieceKind, rolled ? 4 : 1);

    store<int8_t>(piece + kPiecePlayerA, kNoPlayer);
    store<int8_t>(piece + kPiecePlayerB, kNoPlayer);
    store<int8_t>(piece + kPieceByte11, kNoPlayer);
    call_game<void>(kCachedPos, ctx.world(), frame[kLocalPosX], frame[kLocalPosY], frame[kLocalPosZ]);
    const float spotX = clamp_between(load<float>(frame[kLocalPosX]), -kMaxX, kMaxX);
    const float spotZ = 0.0f > load<float>(frame[kLocalPosZ]) ? -kTouchlineZ : kTouchlineZ;
    call_game<void>(kStorePos, piece, spotX, spotZ);
    store<uint16_t>(piece + kPieceFacing, 0.0f > load<float>(frame[kLocalPosZ]) ? kFacingNegative : kFacingPositive);

    const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    const float dz = load<float>(team + kTeamTargetZ) - load<float>(piece + kSpotZ);
    const float targetX = kPushScale * load<float>(team + kTeamPush) + load<float>(team + kTeamTargetX);
    const float dx = targetX - load<float>(piece + kSpotX);
    store<uint16_t>(piece + kDirection, static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz)));
    call_game<void>(kPrepare, piece);

    const auto for_every_player = [&]() {
        for (int32_t side = 0; side < kTeams; ++side) {
            store<uint32_t>(frame[kLocalTeamOffset], 4 * static_cast<uint32_t>(side));
            for (uint32_t slot = 0; slot < kTeamSlotBytes; slot += 4) {
                const uint32_t teamOffset = load<uint32_t>(frame[kLocalTeamOffset]);
                const uint32_t sideTeam = load<uint32_t>(context.address + kCtxTeams + teamOffset);
                call_game<void>(kPerPlayer, piece, ctx.player(load<int32_t>(sideTeam + kTeamSlots + slot)));
            }
        }
    };
    for_every_player();
    call_game<void>(kSyncFlags, piece);
    store<uint8_t>(piece + kPiecePlayerB, static_cast<uint8_t>(call_game<uint32_t>(kPickFirst, piece)));
    store<uint8_t>(piece + kPiecePlayerC, static_cast<uint8_t>(call_game<uint32_t>(kFindTarget, piece)));
    for_every_player();
    call_game<void>(kFollowUpA, piece);
    call_game<void>(kFollowUpB, piece);
    call_game<void>(kFollowUpC, piece);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EFDF0, player_set_piece_points, game::player::player_set_piece_points)
VS2_GAME_FUNCTION(0x0C0EFBF4, player_set_piece_setup, game::player::player_set_piece_setup)
VS2_GAME_FUNCTION(0x0C0F0418, player_set_piece_points_second_kind, game::player::player_set_piece_points_second_kind)
VS2_GAME_FUNCTION(0x0C0EF78C, player_set_piece_setup_second_kind, game::player::player_set_piece_setup_second_kind)
