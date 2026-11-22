// Target position of a player: the point (x, y, z at +0x4D0) a player aims for, derived from its target index,
// and the replay's version of that choice (the ball position where the player's recorded ball action ends).
#include <algorithm>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kResolveTargetIndex = 0x0C0DE3B0;  // player_replay_action_target(player) -> 29, or -2 for "keep"

// Replay playback: the readers below unpack the recorded frame `frame` into the tables that follow them.
constexpr uint32_t kReadKind4Record = 0x0C0D19EC;  // replay_read_kind4_record(frame, 0)
constexpr uint32_t kReadPlayerFrame = 0x0C0D0EF6;  // replay_read_player_frame(frame, 0)
constexpr uint32_t kReadBallFrame = 0x0C0D09F8;    // replay_read_kind1_record(frame, 0): ball position and owner of the frame

constexpr uint32_t kCaptureMode = 0x0C29E168;      // s8: 5 while a replay plays
constexpr uint32_t kReplayOffset = 0x0C29E128;     // s32: frame being played, relative to the write position
constexpr uint32_t kWritePosition = 0x0C29E130;    // frame number of the write position
constexpr uint32_t kRecordIndex = 0x0C29E15A;      // u8: goal record being played
constexpr uint32_t kGoalRecords = 0x0C29E1A0;      // goal records; halfword +0: number of recorded frames
constexpr uint32_t kGoalRecordSize = 0x78;
constexpr uint32_t kPlaybackTeam = 0x0C29E11A;     // s8 per side: the player slot the kind-4 record names
constexpr uint32_t kPlaybackState = 0x0C29E0AC;    // u32 per player slot: low bits of the kind-4 record
constexpr uint32_t kPlaybackAction = 0x0C29DDA4;   // u32 per player slot: index into the context's action table
constexpr uint32_t kFrameOwnerValid = 0x0C29DD3C;  // u32: 1 when the frame read has a ball owner
constexpr uint32_t kFrameBallPosition = 0x0C29DD28;  // 3 floats: ball position of the frame read

// Fields of an action record (MatchContext::object_array entries).
constexpr uint32_t kActionActive = 24;  // u8: 1 for an active action
constexpr uint32_t kActionLength = 116;  // float: length in frames

// Fields of the player record.
constexpr uint32_t kPlayerFlags = 24;           // word; bit 0x2000 selects the "following" layout of the target
constexpr uint32_t kPlayerTeamSlot = 12;        // s8
constexpr uint32_t kPlayerOwner = 0xD00;        // word: owner record
constexpr uint32_t kPlayerTargetIndex = 0x4CC;  // s32: target index, 0..24 a player, 26..31 special points
constexpr uint32_t kPlayerTargetPos = 0x4D0;    // 3 floats written here
constexpr uint32_t kPlayerSide = 14;            // s8: 0 or 1, selects the kind-4 record's slot byte
constexpr uint32_t kPlayerActionClock = 0x4A0;  // float: position along the current action
constexpr uint32_t kOwnerPosition = 268;        // 3 floats of the owner record: the point of target index 29

// The 3 floats at +0x4D0, written one by one in this order (the sources may alias the destination).
struct TargetPos {
    uint32_t base;
    void set_x(float v) const { store<float>(base + kPlayerTargetPos, v); }
    void set_y(float v) const { store<float>(base + kPlayerTargetPos + 4, v); }
    void set_z(float v) const { store<float>(base + kPlayerTargetPos + 8, v); }
};

}  // namespace

// The replay's choice of target for `player`, made only while a replay plays and only for the player slot the
// current frame's kind-4 record names for the player's side. It looks for the recorded action that plays the ball
// around the current frame - the action the player is in, or the one it starts within the next 16 frames - and
// walks that action frame by frame from its start. If the action runs to its end without the ball getting an
// owner, the ball position at that frame is copied into the owner record's point and 29 (the target index of that
// point) is returned; otherwise -2, "keep the current target".
//
// Frame numbers below are relative to the replay's write position. The forward scans stop 16 (`nearEnd`) or 32
// (`farEnd`) frames ahead of the cursor, or at the goal record's last frame; the backward scan stops at `backLimit`.
int32_t replay_action_target(uint32_t player, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 76;  // six registers, fr15, pr, macl and ten local words
    constexpr int8_t kPlaybackMode = 5;
    constexpr int32_t kKeep = -2;
    constexpr int32_t kTargetOwnerPoint = 29;  // target index, and the kind-4 state that asks for it
    constexpr uint8_t kActive = 1;
    constexpr int32_t kNearFrames = 16, kFarFrames = 32, kBackFrames = 16, kBackFloor = 16, kBackMargin = 4;

    const SavedMacl savedMacl;  // the original keeps its own and its callees' MACL from its caller
    const GuestFrame frame(kSavedBytes);
    if (load<int8_t>(kCaptureMode) != kPlaybackMode) return kKeep;

    const MatchContext ctx(context);
    const uint32_t writePosition = load<uint32_t>(kWritePosition);
    const uint32_t record = kGoalRecords + multiply_u16(kGoalRecordSize, load<uint8_t>(kRecordIndex));
    int32_t cursor = load<int32_t>(kReplayOffset);
    const uint32_t slot = load<uint8_t>(player + kPlayerTeamSlot);
    const int32_t lastFrame = static_cast<int32_t>(load<uint16_t>(record)) - 1;
    const int32_t nearEnd = std::min(cursor + kNearFrames, lastFrame);
    const int32_t farEnd = std::min(cursor + kFarFrames, lastFrame);
    const int32_t backStart = std::max(cursor - kBackFrames, kBackFloor);

    const auto frame_at = [&](int32_t offset) { return writePosition + static_cast<uint32_t>(offset); };
    const auto read_state = [&](int32_t offset) { call_game(kReadKind4Record, frame_at(offset), 0); };
    const auto read_players = [&](int32_t offset) { call_game(kReadPlayerFrame, frame_at(offset), 0); };
    const auto read_ball = [&](int32_t offset) { call_game(kReadBallFrame, frame_at(offset), 0); };
    // The tables are rewritten by every read, so they are looked up afresh each time.
    const auto state = [&] { return load<uint32_t>(kPlaybackState + 4 * slot); };
    const auto action = [&] { return load<uint32_t>(kPlaybackAction + 4 * slot); };
    const auto action_record = [&](uint32_t index) { return load<uint32_t>(ctx.object_array() + 4 * index); };
    const auto is_active = [&](uint32_t index) {
        return load<uint8_t>(action_record(index) + kActionActive) == kActive;
    };

    read_state(cursor);
    const int8_t namedSlot = load<int8_t>(player + kPlayerSide) == 0 ? load<int8_t>(kPlaybackTeam)
                                                                      : load<int8_t>(kPlaybackTeam + 1);
    if (load<int8_t>(player + kPlayerTeamSlot) != namedSlot) return kKeep;

    // Is there an active action now or soon? The kind-4 state 16 frames ahead decides how to look.
    read_state(nearEnd);
    const int32_t next = cursor + 1;
    bool found = false;
    if (state() == static_cast<uint32_t>(kTargetOwnerPoint)) {
        read_players(nearEnd);
        const uint32_t endAction = action();
        if (is_active(endAction)) {
            // Active 16 frames ahead: found when every frame in between records the action of both ends (so,
            // when the current frame's action differs from the end's, only when there is no frame in between).
            read_players(cursor);
            const uint32_t currentAction = action();
            int32_t offset = next;
            if (endAction != currentAction) {
                for (; offset < nearEnd; ++offset) {
                    read_players(offset);
                    const uint32_t recorded = action();
                    if (endAction != recorded || currentAction != recorded) break;
                }
            } else {
                for (; offset < nearEnd; ++offset) {
                    read_players(offset);
                    if (action() != endAction) break;
                }
            }
            found = offset >= nearEnd;
        } else {
            for (int32_t offset = next; offset < farEnd; ++offset) {
                read_players(offset);
                if (action() != endAction) break;
            }
            if (is_active(action())) {
                int32_t offset = next;
                for (; offset <= nearEnd; ++offset) {
                    read_players(offset);
                    if (action() != endAction) break;
                }
                found = offset >= nearEnd + 1;
            }
        }
    } else {
        read_state(cursor);
        if (state() == static_cast<uint32_t>(kTargetOwnerPoint)) {
            read_players(cursor);
            const uint32_t currentAction = action();
            for (int32_t offset = next; offset < farEnd; ++offset) {
                read_players(offset);
                if (action() != currentAction) break;
            }
            if (is_active(action())) {
                found = true;
            } else {
                // The current action is active and not yet played to its end.
                const uint32_t current = action_record(currentAction);
                found = load<uint8_t>(current + kActionActive) == kActive &&
                        load<float>(current + kActionLength) > load<float>(player + kPlayerActionClock);
            }
        }
    }
    if (!found) return kKeep;

    // Find the start of the action: back to its first frame when the current frame is in an active action,
    // otherwise forward to the first frame of one.
    read_players(cursor);
    const uint32_t currentAction = action();
    if (is_active(currentAction)) {
        // The start found is at most 13 frames behind the cursor and never before frame 19.
        const int32_t backLimit = backStart + kBackMargin;
        while (cursor >= backLimit) {
            read_players(cursor - 1);
            if (action() != currentAction) break;
            --cursor;
        }
    } else {
        while (cursor <= nearEnd) {
            read_players(cursor);
            if (is_active(action())) break;
            ++cursor;
        }
    }

    // Walk the action from its start until the ball has an owner or the action is over.
    read_players(cursor);
    const float start = static_cast<float>(cursor);
    const uint32_t played = action_record(action());
    int32_t offset = cursor;
    while (start + load<float>(played + kActionLength) > static_cast<float>(offset)) {
        read_ball(offset);
        if (load<uint32_t>(kFrameOwnerValid) == 1) break;
        ++offset;
    }
    const float end = start + load<float>(played + kActionLength);
    if (end > static_cast<float>(offset)) return kKeep;

    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    read_ball(offset);
    store<float>(owner + kOwnerPosition, load<float>(kFrameBallPosition));
    store<float>(owner + kOwnerPosition + 4, load<float>(kFrameBallPosition + 4));
    store<float>(owner + kOwnerPosition + 8, load<float>(kFrameBallPosition + 8));
    return kTargetOwnerPoint;
}

// Resolves the target index of `player` (asking player_replay_action_target unless it is already 29) and stores the matching position
// in +0x4D0..+0x4D8. Index 0..24 is a player record of the match context; 26/27 are the two goal mouths (+-52.5 on
// x), 28 and 29 points kept in the context, 30 a point relative to the player's own record and 31 leaves the position
// untouched. Everything else takes the position from the world record.
void resolve_target_position(uint32_t player, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 24;  // three saved registers, the return address and two local words
    constexpr int32_t kIndexMax = 25;
    constexpr int32_t kIndexGoalA = 26, kIndexGoalB = 27, kIndexPointA = 28, kIndexPointB = 29, kIndexRelative = 30,
                      kIndexKeep = 31;
    constexpr int32_t kResolveKeep = -2;
    constexpr uint32_t kFlagFollowing = 0x2000;
    constexpr uint32_t kCtxPointA = 28;                // pointer to 3 floats
    constexpr uint32_t kCtxObjects = 56;               // pointer to object pointers by slot number
    constexpr uint32_t kWorldRecord = 14488;           // offset in the world record: pointer to a position record
    constexpr uint32_t kOwnerPos = 268;                // 3 floats in the owner record
    constexpr uint32_t kTargetRecLimit = 2036;         // float in a target record, compared with the world's
    constexpr uint32_t kTargetRecPos = 2032;           // 3 floats in a target record
    constexpr uint32_t kTargetRecAlt = 2480;           // 3 floats (1920 + 512 + 48)
    constexpr uint32_t kTargetRecSide = 1136;          // floats at +1136 and +1144 in a target record
    constexpr uint32_t kSelfPos = 2032;                // 3 floats in the player's own record
    constexpr uint32_t kSlotGate = 0x0C29E168;         // s8: 5 enables the extra check of target index 29
    constexpr uint32_t kGoalBase = 0x0C29E128, kGoalOffset = 0x0C29E130;  // words added into an address
    constexpr uint32_t kTeamTable = 0x0C29DDA4;        // word per team slot: object slot number
    constexpr uint32_t kTeamLimit = 0x0C29DE54;        // float per team slot
    constexpr uint32_t kObjectLimit = 116;             // float in an object record
    constexpr uint32_t kTargetLimit = 12;              // float +12 of the world position record

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const int32_t initialIndex = static_cast<int32_t>(load<uint32_t>(player + kPlayerTargetIndex));
    int32_t index = initialIndex;
    if (index != kIndexPointB) {
        const int32_t resolved = static_cast<int32_t>(call_game<uint32_t>(kResolveTargetIndex, player));
        if (resolved != kResolveKeep) index = resolved;
    }
    const TargetPos pos{player};
    const uint32_t world = load<uint32_t>(context.address + 0x04);
    const auto world_float = [&](uint32_t offset) {
        return load<float>(load<uint32_t>(world + kWorldRecord) + offset);
    };

    if (index >= 0 && index < kIndexMax) {
        const uint32_t target = ctx.player(index);
        if ((load<uint32_t>(player + kPlayerFlags) & kFlagFollowing) != 0) {
            const float worldLimit = world_float(kTargetLimit);
            const float targetLimit = load<float>(target + kTargetRecLimit);
            if (worldLimit > targetLimit) {
                pos.set_x(load<float>(target + kTargetRecPos));
                pos.set_y(load<float>(target + kTargetRecLimit));
                pos.set_z(load<float>(target + kTargetRecPos + 8));
            } else {
                pos.set_x(load<float>(target + kTargetRecAlt));
                pos.set_y(load<float>(target + kTargetRecAlt + 4));
                pos.set_z(load<float>(target + kTargetRecAlt + 8));
            }
        } else {
            pos.set_x(load<float>(target + kTargetRecSide));
            pos.set_y(float_from_bits(0x3FCCCCCC));  // 1.6
            pos.set_z(load<float>(target + kTargetRecSide + 8));
        }
        return;
    }

    if (index == kIndexGoalA || index == kIndexGoalB) {
        const float x = index == kIndexGoalA ? 52.5f : -52.5f;
        pos.set_x(x);
        pos.set_y(0.0f);
        pos.set_z(0.0f);
        return;
    }
    if (index == kIndexPointA) {
        pos.set_x(load<float>(load<uint32_t>(context.address + kCtxPointA)));
        pos.set_y(load<float>(load<uint32_t>(context.address + kCtxPointA) + 4));
        pos.set_z(load<float>(load<uint32_t>(context.address + kCtxPointA) + 8));
        return;
    }
    if (index == kIndexPointB) {
        bool useWorld = false;
        if (load<int8_t>(kSlotGate) == 5 && initialIndex == kIndexPointB) {
            call_game<void>(kReadPlayerFrame, load<uint32_t>(kGoalBase) + load<uint32_t>(kGoalOffset), 0);
            const uint32_t slot = static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)) << 2;
            const uint32_t objects = load<uint32_t>(context.address + kCtxObjects);
            const uint32_t object = objects + (load<uint32_t>(kTeamTable + slot) << 2);
            const float sixteen = 16.0f;
            const float bound = load<float>(load<uint32_t>(object) + kObjectLimit) + sixteen;
            const float limit = static_cast<float>(static_cast<int32_t>(op_ftrc(load<float>(kTeamLimit + slot))));
            useWorld = bound > limit;
        }
        if (!useWorld) {
            pos.set_x(load<float>(owner + kOwnerPos));
            pos.set_y(load<float>(owner + kOwnerPos + 4));
            pos.set_z(load<float>(owner + kOwnerPos + 8));
            return;
        }
    } else if (index == kIndexRelative) {
        pos.set_x(load<float>(player + kSelfPos));
        const float five = 5.0f;
        pos.set_y(load<float>(player + kSelfPos + 4) + five);
        pos.set_z(load<float>(player + kSelfPos + 8));
        return;
    } else if (index == kIndexKeep) {
        return;
    }
    // Any other index (and the unresolved case of 29) takes the world's position record.
    pos.set_x(world_float(8));
    pos.set_y(world_float(12));
    pos.set_z(world_float(16));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DE188, player_resolve_target_position, game::player::resolve_target_position)
VS2_GAME_FUNCTION(0x0C0DE3B0, player_replay_action_target, game::player::replay_action_target)
