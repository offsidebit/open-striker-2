// The generic start of a ball action record for a player: picks the record's entry (mode 1: entry 1 for side 1,
// entry 0 for side 0; any other mode: entry 2), resets the record, runs the main set-up and the heading, then the
// motion row, the pass scan and the entry's target updates, and finally limits the target point of the entry's
// target player. In modes other than 1 a ball that is not rising and a valid ball target take a short cut, and the
// entry also gets the player's position, its classification against the team and the side code of the clock phase 3.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kResetSlotRecord = 0x0C0AD772;     // ai_reset_slot_record(record)
constexpr uint32_t kSetupMain = 0x0C0AEA2C;           // ball_action_setup_main(record, player) -> word for +136
constexpr uint32_t kActionHeading = 0x0C0B0D3A;       // ball_action_heading(record, player)
constexpr uint32_t kStartMotionRow = 0x0C0B145A;      // player_start_motion_row(record, player) -> 1 after a follow-up
constexpr uint32_t kPassScan = 0x0C0B436E;            // ball_pass_scan(record, player)
constexpr uint32_t kClampHeading = 0x0C0B22A2;        // ball_clamp_heading_to_window(record, player)
constexpr uint32_t kSelectFallback = 0x0C0B22E2;      // ball_entry_select_player_fallback(record, player)
constexpr uint32_t kTargetUpdate = 0x0C0B4EC0;        // ball_entry_target_update(record, player)
constexpr uint32_t kDistanceSwap = 0x0C0B1578;        // ball_entry_distance_action_swap(record)
constexpr uint32_t kBoostSpeed = 0x0C0B16A6;          // ball_boost_entry_speed(record, player)
constexpr uint32_t kAdvanceMotion = 0x0C0B1110;       // player_advance_motion(record, player)
constexpr uint32_t kEvaluateMotion = 0x0C0B12B2;      // player_evaluate_motion(record, forced)
constexpr uint32_t kAimEntryPoint = 0x0C0B19A4;       // ball_aim_entry_point(record) -> 1 for a curved code-6 aim
constexpr uint32_t kLimitTargetPoint = 0x0C0C8F74;    // player_limit_target_point(ai, entry, &z, mode)
constexpr uint32_t kValidBallTarget = 0x0C0B1F12;     // player_is_valid_ball_target(record, player) -> 0/1
constexpr uint32_t kTakeBallShortCut = 0x0C0B1FB0;    // ball_action_set_launch_vector(record, player)
constexpr uint32_t kCountLaneSettled = 0x0C0B1C30;    // player_count_lane_settled(record, player)
constexpr uint32_t kClassifyPoint = 0x0C100564;       // player_classify_point(team, x, z) -> flag
constexpr uint32_t kResetAfterTake = 0x0C0B1CCC;      // player_reset_ball_after_take(record, player)
constexpr uint32_t kModeAllowedBits = 0x0C113202;     // player_mode_allowed_bits(bit) -> non-zero when allowed
constexpr uint32_t kEntrySideCode = 0x0C0AD9C8;       // ball_entry_side_code(mode, target s8, actor s8) -> code

// Mode 1 saves r8..r13, pr and MACL; the other modes also keep one local word (the team record, later the clock).
constexpr uint32_t kFrameSingle = 6 * 4 + 4 + 4;
constexpr uint32_t kFrameGeneral = 6 * 4 + 4 + 4 + 4;

// The match context (r14).
constexpr uint32_t kCtxState = 8;
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxFocus = 24;
constexpr uint32_t kCtxClock = 52;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kWorldBall = 14488;     // word: the ball record
constexpr uint32_t kBallRise = 24;         // float: the short cut needs it not positive
constexpr uint32_t kFocusKind = 10;        // u8
constexpr uint8_t kFocusKindNear = 5;
constexpr uint32_t kClockPhase = 4;        // s16
constexpr uint32_t kClockMode = 8;         // s16
constexpr int16_t kPhaseSideCode = 3;
constexpr int16_t kModeAlwaysA = 1, kModeAlwaysB = 12;
constexpr uint32_t kModeBitSideCode = 2;
constexpr uint32_t kStateSideCode = 112;   // word in the match state: receives the side code

// The ball action record.
constexpr uint32_t kRecordEntries = 0, kEntrySize = 44;
constexpr uint32_t kRecordEntryIndex = 132;  // u8
constexpr uint32_t kRecordSetup = 136;       // word: ball_action_setup_main's result
constexpr uint32_t kRecordHeading = 148;     // s16
constexpr uint32_t kRecordMode = 173;        // u8: the mode passed in
constexpr uint32_t kRecordForceMode = 236;   // u8: 2 forces the motion evaluation
constexpr uint32_t kRecordLateStart = 252;   // word: 1 when the AI record's +40 is 6 or more
constexpr uint32_t kRecordFacing = 308;      // word: set to 1 when the entry faces the AI heading
constexpr uint32_t kRecordAimed = 316;       // word: non-zero skips ball_aim_entry_point

// An entry of the record.
constexpr uint32_t kEntryX = 28, kEntryZ = 32;    // floats: the player's position (general modes)
constexpr uint32_t kEntryPointClass = 36;         // u8: player_classify_point of that position
constexpr uint32_t kEntryKind = 37;               // u8
constexpr uint32_t kEntryActor = 38;              // s8: the player's index (+12)
constexpr uint32_t kEntryTarget = 39;             // s8: the target player's index, -2 for none
constexpr uint32_t kEntryLimitedZ = 4;            // float handed to player_limit_target_point
constexpr int8_t kNoTarget = -2;
constexpr uint8_t kKindPlain = 0, kKindNear = 5, kKindNoLimit = 12;

// The player record and its AI record.
constexpr uint32_t kPlayerIndex = 12;   // s8
constexpr uint32_t kPlayerSide = 14;    // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiStage = 40;       // word
constexpr uint32_t kAiHeading = 660;    // s16
constexpr int32_t kLateStage = 6;
constexpr uint32_t kFacingWindow = 12287;

constexpr uint8_t kModeSingle = 1;
constexpr uint8_t kEntryGeneral = 2;
constexpr uint8_t kForceEvaluation = 2;
constexpr int32_t kLimitMode = 2;

uint32_t ai_of_player(ContextPointer context, int32_t index) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxPlayers + 4 * index) + kPlayerAi);
}

// The entry the record's index selects (the multiply leaves its product in MACL, as the original's mulu.w).
uint32_t current_entry(uint32_t record) {
    return record + kRecordEntries + multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
}

// The common opening: the late-start flag, the record reset, the main set-up and heading, and in the near focus
// kind the facing flag (entry kind 5, or kind 0 with the record's heading within 12287 of the AI record's).
void open_action(ContextPointer context, uint32_t record, uint32_t player, uint32_t ai, uint32_t entry) {
    const bool late = static_cast<int32_t>(load<uint32_t>(ai + kAiStage)) >= kLateStage;
    store<uint32_t>(record + kRecordLateStart, late ? 1 : 0);
    call_game<void>(kResetSlotRecord, record);
    store<uint32_t>(record + kRecordSetup, call_game<uint32_t>(kSetupMain, record, player));
    call_game<void>(kActionHeading, record, player);
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxFocus) + kFocusKind) != kFocusKindNear) return;
    const uint8_t kind = load<uint8_t>(entry + kEntryKind);
    if (kind == kKindNear) {
        store<uint32_t>(record + kRecordFacing, 1);
    } else if (kind == kKindPlain) {
        const int32_t delta =
            static_cast<int16_t>(load<int16_t>(record + kRecordHeading) - load<int16_t>(ai + kAiHeading));
        const uint32_t size = static_cast<uint32_t>(delta < 0 ? -delta : delta) & 0xFFFF;
        if (size < kFacingWindow) store<uint32_t>(record + kRecordFacing, 1);
    }
}

// The motion row and the pass scan, then the entry's target choice and updates (the lane count only in the general
// modes), the speed boosts and one motion step. Returns ball_aim_entry_point's result, or 0 when it was skipped.
uint32_t run_entry(uint32_t record, uint32_t player, uint32_t entry, bool general) {
    if (call_game<int32_t>(kStartMotionRow, record, player) != 0) {
        call_game<void>(kPassScan, record, player);
        call_game<void>(kClampHeading, record, player);
    }
    if (load<int8_t>(entry + kEntryTarget) == kNoTarget) call_game<void>(kSelectFallback, record, player);
    if (load<int8_t>(entry + kEntryTarget) != kNoTarget) {
        if (general) call_game<void>(kCountLaneSettled, record, player);
        call_game<void>(kTargetUpdate, record, player);
        call_game<void>(kDistanceSwap, record);
    }
    call_game<void>(kBoostSpeed, record, player);
    const int32_t forced = load<uint8_t>(record + kRecordForceMode) == kForceEvaluation ? 1 : 0;
    store<int8_t>(entry + kEntryActor, load<int8_t>(player + kPlayerIndex));
    call_game<void>(kAdvanceMotion, record, player);
    call_game<void>(kEvaluateMotion, record, forced);
    if (load<uint32_t>(record + kRecordAimed) != 0) return 0;
    return call_game<uint32_t>(kAimEntryPoint, record, player);
}

// Whether the entry's target point gets limited: a target, no curved aim, and not entry kind 12.
bool limits_target(uint32_t entry, uint32_t aimed) {
    return load<int8_t>(entry + kEntryTarget) != kNoTarget && aimed == 0 &&
           load<uint8_t>(entry + kEntryKind) != kKindNoLimit;
}

}  // namespace

// ball_start_action_generic @0C0AD808 (record, player, mode). The record's mode byte is stored first. Mode 1
// limits the target with a tail call after restoring MACL; the other modes call it and go on with the position,
// the classification, the take-over reset and, in clock phase 3 (mode bit 2 allowed, or clock modes 1 and 12), the
// side code into the match state's +112.
void start_action_generic(uint32_t record, uint32_t player, uint32_t mode, ContextPointer context) {
    store<uint8_t>(record + kRecordMode, static_cast<uint8_t>(mode));
    if (mode == kModeSingle) {
        uint32_t entry, aimed;
        {
            const SavedMacl savedMacl;
            const GuestFrame frame(kFrameSingle);
            const int8_t side = load<int8_t>(player + kPlayerSide);
            const uint32_t ai = load<uint32_t>(player + kPlayerAi);
            store<uint8_t>(record + kRecordEntryIndex, side != 0 ? 1 : 0);
            entry = current_entry(record);
            open_action(context, record, player, ai, entry);
            aimed = run_entry(record, player, entry, false);
            if (!limits_target(entry, aimed)) return;
        }
        tail_call_game<void>(kLimitTargetPoint, ai_of_player(context, load<int8_t>(entry + kEntryTarget)), entry,
                             entry + kEntryLimitedZ, kLimitMode);
        return;
    }

    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameGeneral);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * load<int8_t>(player + kPlayerSide));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<uint8_t>(record + kRecordEntryIndex, kEntryGeneral);
    const uint32_t entry = current_entry(record);
    open_action(context, record, player, ai, entry);

    // A ball that is not rising, at a valid target: the short cut, which only records the acting player.
    const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
    if (!(load<float>(ball + kBallRise) > 0.0f) && call_game<int32_t>(kValidBallTarget, record, player) != 0) {
        call_game<void>(kTakeBallShortCut, record, player);
        store<int8_t>(entry + kEntryActor, load<int8_t>(player + kPlayerIndex));
        return;
    }

    const uint32_t aimed = run_entry(record, player, entry, true);
    if (limits_target(entry, aimed)) {
        call_game<void>(kLimitTargetPoint, ai_of_player(context, load<int8_t>(entry + kEntryTarget)), entry,
                        entry + kEntryLimitedZ, kLimitMode);
    }
    store<uint32_t>(entry + kEntryX, load<uint32_t>(player + kPlayerX));
    store<uint32_t>(entry + kEntryZ, load<uint32_t>(player + kPlayerZ));
    store<uint8_t>(entry + kEntryPointClass, call_game<uint8_t>(kClassifyPoint, team, load<float>(player + kPlayerX),
                                                                 load<float>(player + kPlayerZ)));
    call_game<void>(kResetAfterTake, record, player);

    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    if (load<int16_t>(clock + kClockPhase) != kPhaseSideCode) return;
    const auto clock_mode = [&] { return load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMode); };
    const bool allowed =
        (load<int16_t>(clock + kClockMode) != 0 && call_game<int32_t>(kModeAllowedBits, kModeBitSideCode) != 0) ||
        clock_mode() == kModeAlwaysA || clock_mode() == kModeAlwaysB;
    if (!allowed) return;
    const uint32_t destination = load<uint32_t>(context.address + kCtxState) + kStateSideCode;
    uint8_t code;
    {
        // The original keeps the destination pushed across the call.
        const PushedWords saved{destination};
        code = call_game<uint8_t>(kEntrySideCode, int32_t{0}, int32_t{load<int8_t>(entry + kEntryTarget)},
                                  int32_t{load<int8_t>(entry + kEntryActor)});
    }
    store<uint32_t>(destination, code);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AD808, ball_start_action_generic, game::player::start_action_generic)
