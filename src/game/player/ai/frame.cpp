// Per-frame AI bookkeeping of a player: the point it heads for, the state-flag resync and the pair-metric check.
//
// Most of these functions work on the player's AI record, the record a player points to at +0xD00 (it points back
// to the player at +0x00). Offsets inside it are named `kAi...`.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;  // floats of a player

// Squared distances below this count as "no distance" (1e-7, the game's usual threshold).
constexpr uint32_t kCoincidentSquaredBits = 0x33D6BF94;

// Planar distance of (dx, dz), with the game's guard against the square root of a tiny value. The game squares dz
// first and adds dx * dx to it.
float planar_distance(float dx, float dz) {
    const float kCoincidentSquared = float_from_bits(kCoincidentSquaredBits);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    return kCoincidentSquared > squared ? 0.0f : std::sqrt(squared);
}

// Game routines called through the game's calling convention.
constexpr uint32_t kMatchTrackPos = 0x0C071DB2;       // match_track_pos(world, entry, x*, z*)
constexpr uint32_t kChooseTargetPoint = 0x0C0E1D94;   // ai_choose_target_point(player, x*, z*, word*) -> mode
constexpr uint32_t kSyncStateFlag = 0x0C068F28;       // player_sync_state_flag(record, player)
constexpr uint32_t kPairMetric = 0x0C07BD40;          // player_pair_metric(player, pair, value*) -> 1 when written
constexpr uint32_t kUpdateRolePose = 0x0C0E6B64;      // ai_update_pose(ai, mode)
constexpr uint32_t kUpdateRolePoseTail = 0x0C0E6D94;  // sub_0c0e6d94(ai, mode)
constexpr uint32_t kResetPlayerState = 0x0C0F5790;    // player_reset_action_slot_state(record, player, 0, ai)
// The state-block routines (block, player[, value]).
constexpr uint32_t kRecordStateChange = 0x0C06A724;   // player_record_state_change
constexpr uint32_t kBlockResetA = 0x0C06A990;         // ai_refresh_from_entry
constexpr uint32_t kResetToDefault = 0x0C06B038;      // player_reset_to_default
constexpr uint32_t kBlockResetB = 0x0C06A8F2;         // ai_start_formation_step
constexpr uint32_t kBlockSetValue = 0x0C070378;       // ai_reset_on_state_entry(block, player, value)
constexpr uint32_t kResetMotionState = 0x0C063688;    // player_reset_motion_state

}  // namespace

// Picks the point (x, z), a word and a mode byte the player's AI works towards this frame, and stores them in the AI
// record with the distance and heading from the player to the point. Done once: the latch at +0x23D is set at the end
// and makes later calls return at once. The point comes from, in order of preference:
//  * the stored point (+0x20C/+0x210) when the context's object flag is set (word = distance / 0.1, mode 9);
//  * the point at +0x37C/+0x380 with word +0x354 and mode +0xA9 when +0xEC is 1;
//  * the event track (match_track_pos, entry 12, mode 9) for a player of the controlling team (its team byte equals
//    the state's +0x3C) whose bit 10 of +0x18 is set and whose AI byte +0x344 is clear;
//  * otherwise sub_0c0e1d94, which also returns the mode.
// The three values pass through stack slots because the callees write them through pointers.
void player_ai_pick_target_point(uint32_t player, ContextPointer context) {
    constexpr uint32_t kAiLatch = 0x23D;             // s8: point already picked
    constexpr uint32_t kAiStoredX = 0x20C, kAiStoredZ = 0x210;
    constexpr uint32_t kAiPresetFlag = 0xEC;         // u8, 1 selects the preset point
    constexpr uint32_t kAiPresetX = 0x37C, kAiPresetZ = 0x380, kAiPresetWord = 0x354, kAiPresetMode = 0xA9;
    constexpr uint32_t kAiTrackGate = 0x344;         // s8, non-zero keeps the player off the event track
    constexpr uint32_t kAiPointX = 0x240, kAiPointZ = 0x244, kAiPointWord = 0x248, kAiPointMode = 0x24C;
    constexpr uint32_t kAiDistance = 0x250;          // float
    constexpr uint32_t kAiHeading = 0x254;           // word, low 16 bits of the angle routine's result
    constexpr uint32_t kContextObject = 0x18;        // pointer in the match context; its s8 at +0x0A is a flag
    constexpr uint32_t kObjectFlag = 0x0A;
    constexpr uint32_t kStateTeam = 0x3C;            // word in the match state record
    constexpr uint32_t kPlayerTeam = 0x0C;           // s8
    constexpr uint32_t kPlayerFlags = 0x18;          // word; bit 10 enables the event track
    constexpr uint32_t kTrackBit = 10;
    constexpr uint32_t kTrackEntry = 12;
    constexpr int8_t kModeFixed = 9;
    constexpr uint32_t kTenthBits = 0x3DCCCCCC;      // 0.099999994f: the word is the distance in tenths
    constexpr uint32_t kFrameBytes = 32;             // r11-r13, fr15, pr and 12 bytes of locals

    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    if (load<int8_t>(ai + kAiLatch) != 0) return;

    const GuestFrame frame(kFrameBytes);
    const uint32_t pointX = frame[4], pointZ = frame[0], pointWord = frame[8];
    uint32_t mode;
    const uint32_t object = load<uint32_t>(context.address + kContextObject);
    if (load<int8_t>(object + kObjectFlag) != 0) {
        store<float>(pointX, load<float>(ai + kAiStoredX));
        store<float>(pointZ, load<float>(ai + kAiStoredZ));
        const float distance = planar_distance(load<float>(player + kPositionX) - load<float>(pointX),
                                               load<float>(player + kPositionZ) - load<float>(pointZ));
        store<uint32_t>(pointWord, op_ftrc(distance / float_from_bits(kTenthBits)));
        mode = kModeFixed;
    } else if (load<uint8_t>(ai + kAiPresetFlag) == 1) {
        store<uint32_t>(pointX, load<uint32_t>(ai + kAiPresetX));
        store<uint32_t>(pointZ, load<uint32_t>(ai + kAiPresetZ));
        store<uint32_t>(pointWord, load<uint32_t>(ai + kAiPresetWord));
        mode = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ai + kAiPresetMode)));
    } else if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeam))) ==
                   load<uint32_t>(ctx.state() + kStateTeam) &&
               ((load<uint32_t>(player + kPlayerFlags) >> kTrackBit) & 1) == 1 &&
               load<int8_t>(ai + kAiTrackGate) == 0) {
        store<uint32_t>(pointWord, kTrackEntry);
        call_game<void>(kMatchTrackPos, ctx.world(), kTrackEntry, pointX, pointZ);
        mode = kModeFixed;
    } else {
        mode = call_game<uint32_t>(kChooseTargetPoint, player, pointX, pointZ, pointWord);
    }

    store<float>(ai + kAiDistance, planar_distance(load<float>(player + kPositionX) - load<float>(pointX),
                                                   load<float>(player + kPositionZ) - load<float>(pointZ)));
    const float towardsZ = load<float>(pointZ) - load<float>(player + kPositionZ);
    const uint32_t angleRoutine = load<uint32_t>(context.address);
    const float towardsX = load<float>(pointX) - load<float>(player + kPositionX);
    const int32_t heading = call_game<int32_t>(angleRoutine, towardsX, towardsZ);
    store<uint32_t>(ai + kAiHeading, static_cast<uint16_t>(heading));
    store<uint32_t>(ai + kAiPointX, load<uint32_t>(pointX));
    store<uint32_t>(ai + kAiPointZ, load<uint32_t>(pointZ));
    store<uint32_t>(ai + kAiPointWord, load<uint32_t>(pointWord));
    store<uint8_t>(ai + kAiPointMode, static_cast<uint8_t>(mode));
    store<uint8_t>(ai + kAiLatch, 1);
}

// Re-copies the team state code into the AI record's state block (+0x274, via player_sync_state_flag) and clears the
// block's byte +0x31. Only while the AI is active (+0x18) and the block's +0xC5 is clear, and then when any of these
// holds, tested in this order:
//  * the entry looked up for the block (its u8 at +3) exceeds the animation's remaining frames (+0x4A0 - +0x4A8);
//  * bit 11 of the player's +0x18 is set;
//  * the AI's +0x18 is 3 but its +0x19 is not;
//  * the AI's +0x15 and its word +0x30 are both clear;
//  * the block's +0xD0 is 1, its +0x56 is 1 or 7 and its +0x51 differs from the AI's +0x41.
void player_ai_resync_state(uint32_t ai) {
    constexpr uint32_t kAiActive = 0x18;          // s8
    constexpr uint32_t kAiSecondary = 0x19;
    constexpr uint8_t kSpecial = 3;
    constexpr uint32_t kAiByte15 = 0x15, kAiWord30 = 0x30, kAiByte41 = 0x41;
    constexpr uint32_t kAiStateBlock = 0x274;     // inline record handed to the state routines
    constexpr uint32_t kBlockBusy = 0xC5;         // s8
    constexpr uint32_t kBlockGate = 0xD0;         // u8, must be 1 for the last test
    constexpr uint32_t kBlockKind = 0x56;         // u8: 1 and 7 qualify
    constexpr uint32_t kBlockCode = 0x51;         // u8, compared with the AI's s8 +0x41
    constexpr uint32_t kBlockCleared = 0x31;
    constexpr uint32_t kEntryFrames = 3;          // u8 in the looked-up entry
    constexpr uint32_t kPlayerFrame = 0x4A0, kPlayerFrameEnd = 0x4A8;
    constexpr uint32_t kPlayerFlags = 0x18, kForceBit = 11;
    constexpr uint32_t kFrameBytes = 16;          // r11-r13 and pr

    const uint32_t player = load<uint32_t>(ai);
    const uint32_t block = ai + kAiStateBlock;
    if (load<int8_t>(ai + kAiActive) == 0) return;
    if (load<int8_t>(block + kBlockBusy) != 0) return;

    const GuestFrame frame(kFrameBytes);
    const uint32_t entry = call_game<uint32_t>(refs::kEntryLookup, block, player);
    const auto should_resync = [&]() {
        const float remaining = load<float>(player + kPlayerFrame) - load<float>(player + kPlayerFrameEnd);
        const float entryFrames = static_cast<float>(static_cast<int32_t>(load<uint8_t>(entry + kEntryFrames)));
        if (entryFrames > remaining) return true;
        if (((load<uint32_t>(player + kPlayerFlags) >> kForceBit) & 1) == 1) return true;
        if (load<uint8_t>(ai + kAiActive) == kSpecial && load<uint8_t>(ai + kAiSecondary) != kSpecial) return true;
        if (load<int8_t>(ai + kAiByte15) == 0 && load<uint32_t>(ai + kAiWord30) == 0) return true;
        if (load<uint8_t>(block + kBlockGate) != 1) return false;
        const uint8_t kind = load<uint8_t>(block + kBlockKind);
        if (kind != 1 && kind != 7) return false;
        return static_cast<uint32_t>(load<uint8_t>(block + kBlockCode)) !=
               static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ai + kAiByte41)));
    };
    if (!should_resync()) return;
    call_game<void>(kSyncStateFlag, block, player);
    store<uint8_t>(block + kBlockCleared, 0);
}

// Runs the two halves of the role/pose update with the same mode byte (sign-extended).
void player_ai_update_role_pose(uint32_t ai, int32_t mode) {
    constexpr uint32_t kFrameBytes = 12;  // pr and 8 bytes of locals
    const int32_t modeByte = static_cast<int8_t>(mode);
    {
        const GuestFrame frame(kFrameBytes);
        call_game<void>(kUpdateRolePose, ai, modeByte);
    }
    call_game<void>(kUpdateRolePoseTail, ai, modeByte);  // a tail jump in the original
}

// Sets the AI's +0x77 when one of the player's slot pairs has a metric (player_pair_metric) within the pair's
// tolerance of the AI's reference value. The pairs checked depend on the AI's s8 +0x2FE: for 15 or 16, mode 1 is
// chosen when bit 1 of the player's +0x18 is clear and the u8 at [[+0x274]+0x64] is 16, or the bit is set and that
// byte is 12; other values of +0x2FE give mode 0 and 15/16 otherwise mode 2. Mode 0 checks pairs 13-16 and then 9-12,
// mode 1 only pairs 13-16 and mode 2 only pairs 9-12 (the mode is re-read from its stack slot between the passes). A
// pair is only checked when its mask (table 0C192AAC) meets the AI's word in the
// context record's mask array (+0x1F0); the reference values are the floats at +0x2A0 of that record, the tolerances
// the table 0C192958, both indexed like the masks.
void player_ai_check_pair_metrics(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kAiNear = 0x77;            // byte result: 1 when a pair is near its reference
    constexpr uint32_t kAiIndex = 0x04;           // word: the AI's index into the context record's arrays
    constexpr uint32_t kAiStateBlockPointer = 0x274;
    constexpr uint32_t kBlockKind = 0x64;         // word; its low byte is tested
    constexpr uint32_t kAiPosture = 0x2FE;        // s8
    constexpr uint32_t kPlayerFlags = 0x18, kSideBit = 1;
    constexpr uint32_t kContextRecord = 0x28;     // pointer in the match context
    constexpr uint32_t kRecordMasks = 0x1F0;      // words indexed by the AI index
    constexpr uint32_t kRecordReference = 0x2A0;  // floats indexed by the AI index
    constexpr uint32_t kPairMasks = 0x0C192AAC;   // word per pair number
    constexpr uint32_t kPairTolerance = 0x0C192958;  // float per pair number
    constexpr uint32_t kModeNone = 2, kModeHigh = 1;
    constexpr int32_t kHighFirst = 13, kHighLast = 16, kLowFirst = 9, kLowLast = 12;
    constexpr uint32_t kFrameBytes = 44;          // r8-r13, pr and 16 bytes of locals

    const uint32_t player = load<uint32_t>(ai);
    const uint32_t kind = load<uint32_t>(load<uint32_t>(ai + kAiStateBlockPointer) + kBlockKind);
    const uint32_t sideBit = (load<uint32_t>(player + kPlayerFlags) >> kSideBit) & 1;
    const int8_t posture = load<int8_t>(ai + kAiPosture);
    store<uint8_t>(ai + kAiNear, 0);

    const GuestFrame frame(kFrameBytes);
    const uint32_t pairOffsetSlot = frame[0], highValue = frame[8], lowValue = frame[4], modeSlot = frame[12];
    store<uint32_t>(pairOffsetSlot, static_cast<uint8_t>(posture));
    uint32_t mode = 0;
    if (static_cast<uint8_t>(posture) == 15 || static_cast<uint8_t>(posture) == 16) {
        const bool high = (sideBit == 0 && static_cast<uint8_t>(kind) == 16) ||
                          (sideBit == 1 && static_cast<uint8_t>(kind) == 12);
        mode = high ? kModeHigh : kModeNone;
    }
    store<uint32_t>(modeSlot, mode);

    // One pass over pairs first..last; the metric lands in `valueSlot`.
    const auto check_pairs = [&](int32_t first, int32_t last, uint32_t valueSlot) {
        for (int32_t pair = first; pair <= last; ++pair) {
            store<uint32_t>(pairOffsetSlot, 4u * static_cast<uint32_t>(pair));
            const uint32_t record = load<uint32_t>(context.address + kContextRecord);
            const uint32_t aiMask = load<uint32_t>(record + kRecordMasks + 4 * load<uint32_t>(ai + kAiIndex));
            if ((load<uint32_t>(kPairMasks + load<uint32_t>(pairOffsetSlot)) & aiMask) == 0) continue;
            call_game<int32_t>(kPairMetric, player, pair, valueSlot);
            const uint32_t recordAgain = load<uint32_t>(context.address + kContextRecord);
            const float reference = load<float>(recordAgain + kRecordReference + 4 * load<uint32_t>(ai + kAiIndex));
            const float offBy = std::fabs(reference - load<float>(valueSlot));
            if (load<float>(kPairTolerance + load<uint32_t>(pairOffsetSlot)) > offBy) store<uint8_t>(ai + kAiNear, 1);
        }
    };
    if (static_cast<uint8_t>(mode) != kModeNone) check_pairs(kHighFirst, kHighLast, highValue);
    if (load<uint32_t>(modeSlot) == kModeHigh) return;
    check_pairs(kLowFirst, kLowLast, lowValue);
}

// Advances a small request record: a pending request (+0x0C == 1) becomes active (+0x08 = 1, +0x0C = 0), otherwise
// the record goes idle (+0x08 = 0, +0x14 = -2). When it names a player (+0x10 not -2), that player is reset
// (sub_0c0f5790, with its AI's +0x18 and state block +0xC5 cleared first), unless both state block pointers (+0x274,
// +0x278) lead to type-3 descriptors while the block's +0xD0 is set, or the world's bytes +0x3959/+0x3958 are not 1/0.
void player_reset_when_idle(uint32_t record, ContextPointer context) {
    constexpr uint32_t kActive = 0x08, kPending = 0x0C, kPlayerNumber = 0x10, kRequestWord = 0x14;
    constexpr uint32_t kNone = 0xFFFFFFFE;  // -2
    constexpr uint32_t kAiStateBlock = 0x274;
    constexpr uint32_t kBlockFirst = 0x00, kBlockSecond = 0x04;  // descriptor pointers; their u8 +0x13 is a type
    constexpr uint32_t kDescriptorType = 0x13;
    constexpr uint8_t kTypeHeld = 3;
    constexpr uint32_t kBlockGate = 0xD0;     // s8
    constexpr uint32_t kBlockBusy = 0xC5;
    constexpr uint32_t kAiActive = 0x18;
    constexpr uint32_t kWorldEnable = 0x3959, kWorldBlock = 0x3958;  // s8: must be 1 and 0
    const MatchContext ctx(context);
    if (load<uint32_t>(record + kPending) == 1) {
        store<uint32_t>(record + kActive, 1);
        store<uint32_t>(record + kPending, 0);
    } else {
        store<uint32_t>(record + kActive, 0);
        store<uint32_t>(record + kRequestWord, kNone);
    }
    if (load<uint32_t>(record + kPlayerNumber) == kNone) return;
    const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(record + kPlayerNumber)));
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t block = ai + kAiStateBlock;
    if (load<uint8_t>(load<uint32_t>(block + kBlockFirst) + kDescriptorType) == kTypeHeld &&
        load<int8_t>(block + kBlockGate) != 0 &&
        load<uint8_t>(load<uint32_t>(block + kBlockSecond) + kDescriptorType) == kTypeHeld) {
        return;
    }
    const uint32_t world = ctx.world();
    if (load<int8_t>(world + kWorldEnable) != 1) return;
    if (load<int8_t>(world + kWorldBlock) != 0) return;
    store<uint8_t>(ai + kAiActive, 0);
    store<uint8_t>(block + kBlockBusy, 0);
    tail_call_game<void>(kResetPlayerState, record, player, 0u, ai);  // a tail jump in the original
}

// Whether the player may keep turning towards its AI heading: always for the controlled team (the state's +0xE0),
// and otherwise while the AI heading (+0x254) is below 12287 (just under 3/16 of a turn) of the AI's facing (+0x7C),
// or, when it is not, while the AI distance (+0x250) is at most 6 and the facing's second word (+0x84) is within
// that angle of it.
int32_t player_turn_delta_abs(uint32_t player, ContextPointer context) {
    constexpr uint32_t kStateControlledTeam = 0xE0;  // word in the match state record
    constexpr uint32_t kPlayerTeam = 0x0C;           // s8
    constexpr uint32_t kAiFacing = 0x7C, kAiFacingSecond = 0x84, kAiHeading = 0x254;  // s16
    constexpr uint32_t kAiDistance = 0x250;          // float
    constexpr int32_t kTurnLimit = 12287;
    constexpr float kNearDistance = 6.0f;
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    if (load<uint32_t>(ctx.state() + kStateControlledTeam) ==
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeam)))) {
        return 1;
    }
    // |a - b| of two 16-bit angles, as the game computes it (the difference wrapped to 16 bits).
    const auto turn = [&](uint32_t offset) {
        const int32_t delta = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + offset)) -
                                                   static_cast<uint32_t>(load<int16_t>(ai + kAiFacing)));
        return static_cast<int32_t>(static_cast<uint16_t>(delta >= 0 ? delta : -delta));
    };
    if (turn(kAiHeading) < kTurnLimit) return 1;
    if (load<float>(ai + kAiDistance) > kNearDistance) return 0;
    return turn(kAiFacingSecond) >= kTurnLimit ? 0 : 1;
}

// Resets the AI's state block (+0x274) and its player after an event: records the state change when the block has a
// descriptor, runs the block resets, then sets bits 0x51 and clears bits 0x0C of the player's flags (+0x18), sets its
// +0x50 to -1 and clears its +0x5E.
void player_event_cleanup(uint32_t ai) {
    constexpr uint32_t kAiStateBlock = 0x274;
    constexpr uint32_t kPlayerFlags = 0x18;
    constexpr uint32_t kFlagsSet = 0x51, kFlagsCleared = 0x0C;
    constexpr uint32_t kPlayerMarker = 0x50, kPlayerCleared = 0x5E;
    constexpr uint32_t kFrameBytes = 12;  // r12, r13 and pr
    const uint32_t block = ai + kAiStateBlock;
    const uint32_t player = load<uint32_t>(ai);
    const GuestFrame frame(kFrameBytes);
    if (load<uint32_t>(block) != 0) call_game<void>(kRecordStateChange, block, player);
    call_game<void>(kBlockResetA, block, player);
    call_game<void>(kResetToDefault, block, player);
    call_game<void>(kBlockResetB, block, player);
    call_game<void>(kBlockSetValue, block, player, 0u);
    call_game<void>(kResetMotionState, block, player);
    store<uint32_t>(player + kPlayerFlags, (load<uint32_t>(player + kPlayerFlags) | kFlagsSet) & ~kFlagsCleared);
    store<uint8_t>(player + kPlayerMarker, 0xFF);
    store<uint8_t>(player + kPlayerCleared, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E447E, player_ai_pick_target_point, game::player::player_ai_pick_target_point)
VS2_GAME_FUNCTION(0x0C0E6AA0, player_ai_resync_state, game::player::player_ai_resync_state)
VS2_GAME_FUNCTION(0x0C0E68E0, player_ai_update_role_pose, game::player::player_ai_update_role_pose)
VS2_GAME_FUNCTION(0x0C0E8440, player_ai_check_pair_metrics, game::player::player_ai_check_pair_metrics)
VS2_GAME_FUNCTION(0x0C0F8660, player_reset_when_idle, game::player::player_reset_when_idle)
VS2_GAME_FUNCTION(0x0C0E38D8, player_turn_delta_abs, game::player::player_turn_delta_abs)
VS2_GAME_FUNCTION(0x0C0E5ED8, player_event_cleanup, game::player::player_event_cleanup)
