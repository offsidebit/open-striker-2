// Per-player motion, speed and target helpers.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerSlotNumber = 0x44;  // s16
constexpr uint32_t kPlayerState = 0x1E0;      // word; 1 is the "held" state
constexpr uint32_t kPlayerStateByte = 0x2FE;  // byte compared with 71

// Table of byte weights indexed by the player's action code.
constexpr uint32_t kActionWeightTable = 0x0C17AD8E;

// Game routines called through the game's calling convention.
constexpr uint32_t kAnimSetFrame = 0x0C0DA85E;
constexpr uint32_t kClampOffset = 0x0C0C9992;
constexpr uint32_t kStepAxis = 0x0C0C9896;

}  // namespace

// False while the player is held (state 1) or its object has type 19 with a small state byte (below 71).
int32_t player_can_move(uint32_t player, ContextPointer context) {
    constexpr uint32_t kObjectPointer = 0x34;  // in the match context
    constexpr uint32_t kObjectType = 0x10;     // s16
    constexpr int16_t kTypeSpecial = 19;
    constexpr int32_t kStateByteLimit = 71;
    const bool held = load<uint32_t>(player + kPlayerState) == 1;
    if (!held) {
        const uint32_t object = load<uint32_t>(context.address + kObjectPointer);
        if (load<int16_t>(object + kObjectType) != kTypeSpecial) return 1;
    }
    return load<uint8_t>(player + kPlayerStateByte) >= kStateByteLimit ? 1 : 0;
}

// Counts a frame at +0x64 while the player's action (+0xCC) is 4. On entering that action it also seeds +0x1C with a
// float constant, and the frame is only counted when the controlled player's object (the state's +0xB0 index) has
// the id 0x240 at +0x44.
void player_count_kick_frames(uint32_t player, ContextPointer context) {
    constexpr uint32_t kAction = 0xCC;
    constexpr uint8_t kActionKick = 4;
    constexpr uint32_t kControlledIndex = 0xB0;   // in the match state record
    constexpr uint32_t kSeededWord = 0x1C;
    constexpr uint32_t kSeedBits = 0x3FCB4395;
    constexpr int16_t kRequiredId = 0x240;
    constexpr uint32_t kFrameCounter = 0x64;
    const MatchContext ctx(context);
    if (load<uint8_t>(player + kAction) == kActionKick) {
        const uint32_t controlled = ctx.player(load<int32_t>(ctx.state() + kControlledIndex));
        store<uint32_t>(player + kSeededWord, kSeedBits);
        if (load<int16_t>(controlled + kPlayerSlotNumber) != kRequiredId) return;
    }
    store<uint16_t>(player + kFrameCounter, static_cast<uint16_t>(load<int16_t>(player + kFrameCounter) + 1));
}

// Whether the record's team (+0x0E) lists the record's index (+0x0C) in its word at +0x318, and the object of the
// record's slot (+0x44) has a type (+0x10) in 9..18. Writes 1 to `flag` and returns 1 on success.
int32_t player_anim_check(uint32_t flag, uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordTeamByte = 0x0E;
    constexpr uint32_t kRecordIndexByte = 0x0C;
    constexpr uint32_t kTeamIndexWord = 0x318;
    constexpr uint32_t kObjectType = 0x10;
    constexpr uint8_t kTypeFirst = 9, kTypeLast = 18;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(record + kRecordTeamByte));
    if (load<uint32_t>(team + kTeamIndexWord) != static_cast<uint32_t>(load<int8_t>(record + kRecordIndexByte)))
        return 0;
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * load<int16_t>(record + kPlayerSlotNumber));
    const uint8_t type = load<uint8_t>(object + kObjectType);
    if (type < kTypeFirst || type > kTypeLast) return 0;
    store<uint8_t>(flag, 1);
    return 1;
}

// True when the byte at `playerIndex` is not the controlling slot and the state record's slot matches the world's
// owner, with the state record's word +0xD4 clear.
int32_t player_is_switch_candidate(uint32_t playerIndexAddress, ContextPointer context) {
    constexpr uint32_t kWorldOwner = 0x38B4;
    constexpr uint32_t kStateSlot = 0x34;
    constexpr uint32_t kStateGate = 0xD4;
    const MatchContext ctx(context);
    const uint32_t state = ctx.state();
    if (load<uint32_t>(state + kStateSlot) != load<uint32_t>(ctx.world() + kWorldOwner)) return 0;
    const uint32_t state_again = ctx.state();
    if (load<uint32_t>(state_again + kStateSlot) == static_cast<uint32_t>(load<int8_t>(playerIndexAddress))) return 0;
    return load<uint32_t>(state_again + kStateGate) == 0 ? 1 : 0;
}

// Shifts the player's position (+0x470, +0x478) and the x/z pair at +0x30/+0x38 of each of its 22 slot blocks (64 bytes
// apart from +0x780) by (dx, dz).
void player_shift_position(uint32_t player, float dx, float dz) {
    constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;
    constexpr uint32_t kBlocks = 0x780, kBlocksEnd = 0x580;
    constexpr uint32_t kBlockSize = 64;
    constexpr uint32_t kBlockX = 0x30, kBlockZ = 0x38;
    store<float>(player + kPositionX, load<float>(player + kPositionX) + dx);
    store<float>(player + kPositionZ, load<float>(player + kPositionZ) + dz);
    for (uint32_t offset = 0; offset < kBlocksEnd; offset += kBlockSize) {
        const uint32_t block = player + kBlocks + offset;
        store<float>(block + kBlockX, load<float>(block + kBlockX) + dx);
        store<float>(block + kBlockZ, load<float>(block + kBlockZ) + dz);
    }
}

// Stores a target point (x, z) at +0x20C/+0x210 when it differs from the stored one (or when `force` is set and the
// byte at +0xD0 is clear), counting the change in +0x228 and clearing +0x69; then records the flag (+0xD0, +0xD2), the
// 16-bit value at +0xCC and clears +0x23C.
void player_set_target_pos(uint32_t player, uint32_t force, uint32_t value, float x, float z) {
    constexpr uint32_t kTargetX = 0x20C, kTargetZ = 0x210;
    constexpr uint32_t kChangeCount = 0x228;
    constexpr uint32_t kClearedByte = 0x69;
    constexpr uint32_t kForceByte = 0xD0, kForceCopy = 0xD2;
    constexpr uint32_t kValue = 0xCC;
    constexpr uint32_t kDirtyByte = 0x23C;
    const bool forced = static_cast<int8_t>(force) != 0 && load<int8_t>(player + kForceByte) == 0;
    if (load<float>(player + kTargetX) != x || load<float>(player + kTargetZ) != z || forced) {
        store<float>(player + kTargetX, x);
        store<float>(player + kTargetZ, z);
        store<uint32_t>(player + kChangeCount, load<uint32_t>(player + kChangeCount) + 1);
        store<uint8_t>(player + kClearedByte, 0);
        store<uint8_t>(player + kForceByte, static_cast<uint8_t>(force));
    }
    store<uint8_t>(player + kForceCopy, static_cast<uint8_t>(force));
    store<uint32_t>(player + kValue, value & 0xFFFF);
    store<uint8_t>(player + kDirtyByte, 0);
}

// "c - k * x" clamped to 0..100, used as a scale: returns y / (34 / ((clamped * team factor) / 100 + epsilon)).
// k is the team's float at +0x34, the factor the team's float at +0x2BC.
float player_clamp_offset(uint32_t player, float x, float y, ContextPointer context) {
    constexpr float kBase = 157.5f;
    constexpr float kMax = 100.0f;
    constexpr float kNumerator = 34.0f;
    const float kEpsilon = float_from_bits(0x38D1B717);
    constexpr uint32_t kTeamSlope = 0x34, kTeamFactor = 0x2BC;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    float offset = -(load<float>(team + kTeamSlope) * x) + kBase;
    if (0.0f > offset) {
        offset = 0.0f;
    } else if (offset > kMax) {
        offset = kMax;
    }
    const float scaled = offset * load<float>(team + kTeamFactor) / kMax + kEpsilon;
    return y / (kNumerator / scaled);
}

// The weight-table byte of the player's action code (+0x11, or +0x13 when the team's +0x7C byte is set), raised to 1
// or 2 by a few special cases of the team's word at +0x278 against the player's word at +4.
int32_t player_get_axis_value(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamMode = 0x7C;
    constexpr uint32_t kActionIdle = 0x11, kActionAlt = 0x13;
    constexpr uint32_t kTeamLink = 0x278, kPlayerLink = 0x04;
    constexpr uint32_t kPlayerFlag = 0xB0;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    const int32_t action = load<int8_t>(player + (load<int8_t>(team + kTeamMode) == 0 ? kActionIdle : kActionAlt));
    int32_t value = load<int8_t>(kActionWeightTable + action);
    const bool linked = load<uint32_t>(team + kTeamLink) == load<uint32_t>(player + kPlayerLink);
    switch (action) {
        case 19:
        case 20:
            if (!linked && load<int8_t>(player + kPlayerFlag) == 3) value = 1;
            break;
        case 3:
        case 4:
            if (linked) value = 2;
            break;
        default: break;
    }
    return value;
}

// Animation ids 276..281 and 900, 904, 905 are kicks.
int32_t player_anim_is_kick(uint32_t player) {
    const int32_t id = load<int16_t>(player + kPlayerSlotNumber);
    return (id >= 276 && id <= 281) || id == 900 || id == 904 || id == 905 ? 1 : 0;
}

// Stores the animation frame: the float at +0x4A0, its integer part at +0x48 and its fraction (scaled to 16 bits) at
// +0x4A.
void player_anim_set_frame(uint32_t player, float frame) {
    constexpr uint32_t kFrameFloat = 0x4A0, kWhole = 0x48, kFraction = 0x4A;
    constexpr float kFractionScale = 65536.0f;
    store<float>(player + kFrameFloat, frame);
    store<uint16_t>(player + kWhole, static_cast<uint16_t>(op_ftrc(frame)));
    const float fraction = frame - static_cast<float>(load<uint16_t>(player + kWhole));
    store<uint16_t>(player + kFraction, static_cast<uint16_t>(op_ftrc(fraction * kFractionScale)));
}

// Speed scale of the player: the team's float at +0x34 times one entry of one of two per-index float tables (+0x144 and
// +0x118 for mode 0, +0x19C and +0x170 otherwise), stored at +0x1CC and +0x1C8 respectively.
void player_set_speed(uint32_t player, uint32_t mode, uint32_t index, ContextPointer context) {
    constexpr uint32_t kTeamScale = 0x34;
    constexpr uint32_t kTableA0 = 0x144, kTableB0 = 0x118;
    constexpr uint32_t kTableA1 = 0x19C, kTableB1 = 0x170;
    constexpr uint32_t kSpeedA = 0x1CC, kSpeedB = 0x1C8;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    const uint32_t offset = 4 * static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(index)));
    const bool primary = static_cast<int8_t>(mode) == 0;
    const uint32_t tableA = primary ? kTableA0 : kTableA1;
    const uint32_t tableB = primary ? kTableB0 : kTableB1;
    store<float>(player + kSpeedA, load<float>(team + kTeamScale) * load<float>(player + tableA + offset));
    const float second = load<float>(player + tableB + offset);
    store<float>(player + kSpeedB, load<float>(team + kTeamScale) * second);
}

// A fixed ground-plane point for a record given by pointer: x = 5 * b + b * n, z = -34, where b is a float of the
// player's team (+0x4C, or +0x48 while the context's +0x34 record has its word +0x54 set) and n the record's signed
// byte at +0x0D.
void player_ground_pos(uint32_t recordAddress, uint32_t outX, uint32_t outZ, ContextPointer context) {
    constexpr uint32_t kRecordTeamByte = 0x0E, kRecordCount = 0x0D;
    constexpr uint32_t kContextRecord = 0x34, kContextRecordGate = 0x54;
    constexpr uint32_t kTeamFloatA = 0x4C, kTeamFloatB = 0x48;
    constexpr float kMultiple = 5.0f, kDepth = -34.0f;
    const MatchContext ctx(context);
    const uint32_t record = load<uint32_t>(recordAddress);
    const uint32_t team = ctx.team(load<int8_t>(record + kRecordTeamByte));
    const uint32_t gated = load<uint32_t>(load<uint32_t>(context.address + kContextRecord) + kContextRecordGate);
    const float base = load<float>(team + (gated == 0 ? kTeamFloatA : kTeamFloatB));
    const float count = static_cast<float>(load<int8_t>(record + kRecordCount));
    store<float>(outX, kMultiple * base + base * count);
    store<float>(outZ, kDepth);
}

// Advances the animation frame (+0x4A0) by its increment (+0x4A8) towards the end value (+0x4A4) unless the flag word
// (+0x18) has one of the "busy" bits 0x1200 set. Reaching the end sets flag 0x800, and 0x200 when the frame is clamped
// to the end (or to 1.0 going backward) instead of wrapping around;
// the new frame is stored through player_anim_set_frame and the byte at +0x50 becomes 0xFF, +0x5E zero.
void advance_animation(uint32_t player) {
    GuestFrame guestFrame(12);  // saved r12, r13 and pr
    constexpr uint32_t kTick = 0x08, kFlags = 0x18;
    constexpr uint32_t kFrame = 0x4A0, kEnd = 0x4A4, kIncrement = 0x4A8;
    constexpr uint32_t kMarkerByte = 0x50, kClearedByte = 0x5E;
    constexpr uint32_t kBusyMask = 0x1200;
    constexpr uint32_t kAtEnd = 0x800, kDirection = 0x400, kEndFlag = 0x100, kWrapped = 0x200;
    store<uint32_t>(player + kTick, load<uint32_t>(player + kTick) + 1);
    uint32_t flags = load<uint32_t>(player + kFlags);
    if ((flags & kBusyMask) != 0) return;
    const float end = load<float>(player + kEnd);
    const float frame = load<float>(player + kFrame);
    const float increment = load<float>(player + kIncrement);
    flags &= ~kAtEnd;
    float next = frame + increment;
    const float afterNext = next + increment;
    const float one = 1.0f;
    if (!(frame > afterNext)) {
        // Moving forward: the end value is the limit.
        flags = end > afterNext ? flags & ~kDirection : flags | kDirection;
        if (!(end > next)) {
            flags |= kAtEnd;
            store<uint8_t>(player + kMarkerByte, 0xFF);
            store<uint8_t>(player + kClearedByte, 0);
            if ((flags & kEndFlag) != kEndFlag) {
                next = end;
                flags |= kWrapped;
            } else {
                next = (next - end) + one;
            }
        }
    } else {
        // Moving backward: the limit is 1.0.
        flags = afterNext > one ? flags & ~kDirection : flags | kDirection;
        if (!(next > one)) {
            flags |= kAtEnd;
            store<uint8_t>(player + kMarkerByte, 0xFF);
            store<uint8_t>(player + kClearedByte, 0);
            if ((flags & kEndFlag) == kEndFlag) {
                next = (next + end) + -one;
            } else {
                next = one;
                flags |= kWrapped;
            }
        }
    }
    call_game<void>(kAnimSetFrame, player, next);
    store<uint32_t>(player + kFlags, flags);
}

// Per-axis step of a player: the team's scale (+0x34) times the player's value for the axis (+0x144 + 4 * axis), less
// the
// clamped offset (player_clamp_offset of the team scale times the speed table entry), plus the team's float at +0x2B4.
// The clamped offset is doubled for a few combinations of the team's lane bytes (+0x3A/+0x3B) and the player's action
// code, while the world's float at +0x3968 is large and the player is not the controlled one.
float player_step_axis(uint32_t player, uint32_t axis, ContextPointer context) {
    GuestFrame frame(20);  // saved r12, r13, fr14, fr15 and pr
    constexpr uint32_t kTeamScale = 0x34, kTeamSpeedSelect = 0xC0, kTeamOffset = 0x2B4, kTeamLaneAbove = 0x3A;
    constexpr uint32_t kTeamLaneBelow = 0x3B, kTeamAltAction = 0x7C;
    constexpr uint32_t kAxisValues = 0x144, kSpeedTableA = 0x118, kSpeedTableB = 0x170;
    constexpr uint32_t kContextFlagRecord = 0x18, kContextFlag = 0x0A;
    constexpr uint32_t kStateController = 0x34;
    constexpr uint32_t kKindByte = 0xB0, kKindMask = 12;
    constexpr uint32_t kWorldSignal = 0x3968;
    constexpr uint32_t kActionIdle = 0x11, kActionAlt = 0x13;
    const float kSignalLimit = float_from_bits(0x41119999);
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    const uint32_t offset = 4 * static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(axis)));
    float base = load<float>(team + kTeamScale);
    base *= load<float>(player + kAxisValues + offset);
    const uint32_t table = load<int8_t>(team + kTeamSpeedSelect) == 0 ? kSpeedTableA : kSpeedTableB;
    float scaled = load<float>(team + kTeamScale);
    scaled *= load<float>(player + table + offset);
    float clamped = call_game<float>(kClampOffset, player, scaled, base);
    if (load<int8_t>(load<uint32_t>(context.address + kContextFlagRecord) + kContextFlag) == 0 &&
        load<uint32_t>(ctx.state() + kStateController) !=
            static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamIndex)) &&
        call_game<int32_t>(0x0C10A056, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kKindByte))),
                           kKindMask) != 0) {
        const float signal = load<float>(ctx.world() + kWorldSignal);
        const float magnitude = std::fabs(signal);
        if (magnitude > kSignalLimit) {
            const int32_t action =
                load<int8_t>(player + (load<int8_t>(team + kTeamAltAction) == 0 ? kActionIdle : kActionAlt));
            const int32_t lane = load<int8_t>(team + (signal > 0.0f ? kTeamLaneAbove : kTeamLaneBelow));
            bool doubled = false;
            if (lane == 0) doubled = action == 4 || action == 20;
            if (!doubled) doubled = lane == 1 && (action == 3 || action == 19);
            if (doubled) clamped *= 1.0f + 1.0f;
        }
    }
    return (base - clamped) + load<float>(team + kTeamOffset);
}

// Stores the team scale times the player's value for the axis (table +0x118, or +0x170 when the team's byte +0xC0 is
// set) at `valueOut`, then the axis step (player_step_axis) at `stepOut`; returns the step.
float player_move_axis(uint32_t player, uint32_t axis, uint32_t valueOut, uint32_t stepOut, ContextPointer context) {
    GuestFrame frame(16);  // saved r8, r13 and pr, one local
    constexpr uint32_t kTeamScale = 0x34, kTeamSpeedSelect = 0xC0;
    constexpr uint32_t kSpeedTableA = 0x118, kSpeedTableB = 0x170;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    const uint32_t offset = 4 * static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(axis)));
    const uint32_t table = load<int8_t>(team + kTeamSpeedSelect) == 0 ? kSpeedTableA : kSpeedTableB;
    float value = load<float>(team + kTeamScale);
    value *= load<float>(player + table + offset);
    store<float>(valueOut, value);
    const float step = call_game<float>(kStepAxis, player, axis);
    store<float>(stepOut, step);
    return step;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DA72E, player_anim_step, game::player::advance_animation)

VS2_GAME_FUNCTION(0x0C0BC5A0, player_can_move, game::player::player_can_move)
VS2_GAME_FUNCTION(0x0C0BAB3C, player_count_kick_frames, game::player::player_count_kick_frames)
VS2_GAME_FUNCTION(0x0C0BCE64, player_anim_check, game::player::player_anim_check)
VS2_GAME_FUNCTION(0x0C0FF904, player_is_switch_candidate, game::player::player_is_switch_candidate)
VS2_GAME_FUNCTION(0x0C0DADE4, player_shift_position, game::player::player_shift_position)
VS2_GAME_FUNCTION(0x0C0C869C, player_set_target_pos, game::player::player_set_target_pos)
VS2_GAME_FUNCTION(0x0C0C9992, player_clamp_offset, game::player::player_clamp_offset)
VS2_GAME_FUNCTION(0x0C0C9A04, player_get_axis_value, game::player::player_get_axis_value)
VS2_GAME_FUNCTION(0x0C0BC3BC, player_anim_is_kick, game::player::player_anim_is_kick)
VS2_GAME_FUNCTION(0x0C0DA85E, player_anim_set_frame, game::player::player_anim_set_frame)
VS2_GAME_FUNCTION(0x0C0C9388, player_set_speed, game::player::player_set_speed)
VS2_GAME_FUNCTION(0x0C0CA2DE, player_ground_pos, game::player::player_ground_pos)
VS2_GAME_FUNCTION(0x0C0C9896, player_step_axis, game::player::player_step_axis)
VS2_GAME_FUNCTION(0x0C0C984A, player_move_axis, game::player::player_move_axis)
