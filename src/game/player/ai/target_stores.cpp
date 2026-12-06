// AI steps that store a target for a player: the action-pipeline step with the team-line target, the defending
// player's target point, a slot's random offset from the formation offset table, and a turn request on the
// smoothstep curve.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;   // player_set_target_pos(record, mode, heading, x, z)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;      // rand_float_abs() -> [0, 1)
constexpr uint32_t kPlayerAi = 3328;

}  // namespace

// Sets the player's flags word +24 bits 0x50 and - unless his action id (s16 +68) is 615 (with the kind byte +13 at
// 0 or 4) or 618 (other kinds) - builds the packed action word from the bit source 0C1411B8 (kinds 0 and 4) or
// 0C1411BC in a local halfword and applies it (ai_pipeline_apply_action on the AI record's +628 area, with the
// pushed words 1, 0, 0, 1). Then the AI record gets the target: mode 1, the player's heading +44, x = the team line
// (+76) times 10, z = -34. Returns 7, as the original leaves in r0.
int32_t apply_action_target(uint32_t player, ContextPointer context) {
    constexpr uint32_t kApplyAction = 0x0C061078;   // ai_pipeline_apply_action(area, player, source, &word)
    constexpr uint32_t kActionSource = 0x0C12BE14;
    constexpr uint32_t kBitSourceA = 0x0C1411B8, kBitSourceB = 0x0C1411BC;
    constexpr uint32_t kPlayerFlags = 24, kPlayerKind = 13, kPlayerTeam = 14, kPlayerHeading = 44;
    constexpr uint32_t kPlayerAction = 68, kAiArea = 628, kCtxTeams = 76, kTeamLine = 76;
    constexpr int32_t kActionHold = 615, kActionHoldOther = 618;
    constexpr uint32_t kFlagsSet = 0x50;
    constexpr float kLineFactor = 10.0f, kLineBehind = -34.0f;
    const GuestFrame frame(16);   // r13, r12, pr and the halfword local
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t action = load<int16_t>(player + kPlayerAction);
    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kFlagsSet);
    const int8_t kind = load<int8_t>(player + kPlayerKind);
    uint32_t source = 0;
    if (kind == 0 || kind == 4) {
        if (action != kActionHold) source = kBitSourceA;
    } else if (action != kActionHoldOther) {
        source = kBitSourceB;
    }
    if (source != 0) {
        bitfield_store_u16(frame[0], 10, bitfield_extract_s16(source, 10));
        bitfield_store_u16(frame[0], 2565, bitfield_extract_s16(source, 2565));
        bitfield_store_u16(frame[0], 3841, static_cast<uint32_t>(load<int8_t>(source)) & 1);
        const PushedWords arguments{1, 0, 0, 1};
        // fr4 is whatever the caller left in it: the original never sets it.
        call_game(kApplyAction, ai + kAiArea, player, kActionSource, frame[0]);
    }
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams +
                                         4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeam))));
    call_game(kSetTargetPos, ai, 1u, load<uint32_t>(player + kPlayerHeading), load<float>(team + kTeamLine) * kLineFactor,
              kLineBehind);
    return 7;
}

// The defending player's target: stores the point (x, z) at +160/+168 of the step record `step` and the speed
// 0.11408 at +164, clears +144, and sets the target of the AI record (step +4) with mode 2 toward the angle from the
// player (step +0) to the point; the AI record's word +264 becomes 25, the speed level is stored
// (ai_store_speed_level) and the step's word +56 and byte +34 become 1.
void defend_store_target(uint32_t step, float x, float z, ContextPointer context) {
    constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;   // ai_store_speed_level(step)
    constexpr uint32_t kStepX = 160, kStepSpeed = 164, kStepZ = 168, kStepClear = 144, kStepWord = 56;
    constexpr uint32_t kStepFlag = 34, kAiCode = 264, kPlayerX = 1136, kPlayerZ = 1144;
    const float kSpeed = 0x1.d3458cp-4f;   // 0.11408 (0x3DE9A2C6)
    const GuestFrame frame(28);   // r11-r13, fr14, fr15, pr and the halfword local
    const uint32_t player = load<uint32_t>(step + 0);
    const uint32_t ai = load<uint32_t>(step + 4);
    store<float>(step + kStepX, x);
    store<float>(step + kStepZ, z);
    store<float>(step + kStepSpeed, kSpeed);
    const float dz = z - load<float>(player + kPlayerZ);
    const float dx = x - load<float>(player + kPlayerX);
    const uint16_t heading = static_cast<uint16_t>(context_angle(context, dx, dz));
    store<uint16_t>(frame[0], heading);
    store<uint32_t>(step + kStepClear, 0);
    call_game(kSetTargetPos, ai, 2u, static_cast<uint32_t>(load<uint16_t>(frame[0])), load<float>(step + kStepX),
              load<float>(step + kStepZ));
    store<uint32_t>(ai + kAiCode, 25);
    call_game(kStoreSpeedLevel, step);
    store<uint32_t>(step + kStepWord, 1);
    store<uint8_t>(step + kStepFlag, 1);
}

// Three random numbers place the slot `slot` in one of four cells (the third roll) of its row in the offset table
// 0C12EBB8 (96 bytes per row, chosen by the byte at context +32; 24 bytes per cell: two corner points of three
// floats): x (+0) between the cell's +0 and +12 by the first roll, z (+8) between +8 and +20 and +4 between +4 and
// +16 by the second. x is mirrored when the ball is on the negative side and z when the byte 0C2E6532 is set. Then
// the slot's byte +12 is cleared and +13 set.
void slot_random_offset(uint32_t slot, ContextPointer context) {
    constexpr uint32_t kOffsetTable = 0x0C12EBB8, kRowBytes = 96, kCellBytes = 24;
    constexpr uint32_t kMirrorZ = 0x0C2E6532;
    constexpr uint32_t kCtxWorld = 4, kCtxRowSelect = 32, kWorldBall = 14488, kBallX = 8;
    constexpr float kCells = 4.0f;
    const GuestFrame frame(20);   // r12, r13, fr14, fr15 and pr
    const float first = call_game<float>(kRandomAbs);
    const float second = call_game<float>(kRandomAbs);
    const uint32_t cell = op_ftrc(call_game<float>(kRandomAbs) * kCells);
    const auto corner = [&](uint32_t offset) {
        const uint32_t row = load<uint8_t>(load<uint32_t>(context.address + kCtxRowSelect));
        return load<float>(kOffsetTable + kRowBytes * row + kCellBytes * cell + offset);
    };
    const auto between = [](float low, float high, float t) { return t * (high - low) + low; };
    store<float>(slot + 0, between(corner(0), corner(12), first));
    store<float>(slot + 8, between(corner(8), corner(20), second));
    store<float>(slot + 4, between(corner(4), corner(16), second));
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
    if (0.0f > load<float>(ball + kBallX)) store<float>(slot + 0, -load<float>(slot + 0));
    if (load<uint8_t>(kMirrorZ) != 0) store<float>(slot + 8, -load<float>(slot + 8));
    store<uint8_t>(slot + 12, 0);
    store<uint8_t>(slot + 13, 1);
}

// Turns the record `record` along the smoothstep curve 0C2E4970 at its tick +168 (curve_smoothstep_eval): the value
// times 65536 / 2pi is the angle. The tick advances while util_ge_u32(+172, tick) is 0; when the bytes +164 and +165
// differ the turn is requested (ai_set_turn_request(record, `request`, angle)) and +165 takes +164. Returns the
// angle.
int32_t turn_request_smoothstep(uint32_t record, uint32_t request) {
    constexpr uint32_t kCurve = 0x0C2E4970;           // word: the curve record
    constexpr uint32_t kCurveEval = 0x0C0F9230;       // curve_smoothstep_eval(curve, tick) -> float
    constexpr uint32_t kGreaterEqual = 0x0C0793AE;    // util_ge_u32(a, b) -> 1 when b >= a
    constexpr uint32_t kSetTurnRequest = 0x0C0793E0;  // ai_set_turn_request(record, request, angle)
    constexpr uint32_t kTick = 168, kLastTick = 172, kWanted = 164, kDone = 165;
    const float kUnitsPerRadian = 0x1.45f306p+13f;   // 10430.378 (0x4622F983)
    const GuestFrame frame(20);   // r11-r13, pr and the saved request
    store<uint32_t>(frame[0], request);
    const uint32_t tick = load<uint32_t>(record + kTick);
    const float value = call_game<float>(kCurveEval, load<uint32_t>(kCurve), tick);
    const int32_t angle = static_cast<int32_t>(op_ftrc(value * kUnitsPerRadian));
    if (static_cast<uint8_t>(call_game<uint32_t>(kGreaterEqual, load<uint32_t>(record + kLastTick), tick)) == 0)
        store<uint32_t>(record + kTick, tick + 1);
    if (load<int8_t>(record + kDone) != load<int8_t>(record + kWanted))
        call_game(kSetTurnRequest, record, load<uint32_t>(frame[0]), angle);
    store<int8_t>(record + kDone, load<int8_t>(record + kWanted));
    return angle;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DF458, ai_apply_action_target, game::player::apply_action_target)
VS2_GAME_FUNCTION(0x0C0A150C, ai_defend_store_target, game::player::defend_store_target)
VS2_GAME_FUNCTION(0x0C08F19C, ai_slot_random_offset, game::player::slot_random_offset)
VS2_GAME_FUNCTION(0x0C079448, ai_turn_request_smoothstep, game::player::turn_request_smoothstep)
