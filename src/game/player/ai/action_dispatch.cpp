// The per-frame dispatcher of a player state record (see phase_tick.cpp for the record): it rates the record's
// threshold tier against the ball (or a fixed world x), handles a set-piece case of match phase 9, keeps the record's
// slot in step with the world's event serial, runs the handler of the record's slot (0..12) and finally nudges the
// record's lean byte (+100) up or down.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// State record.
constexpr uint32_t kStateSubject = 0;    // word: subject record
constexpr uint32_t kStatePlayer = 4;     // word: the player the record drives
constexpr uint32_t kStateSlot = 8;       // u8: handler index
constexpr uint32_t kStateFlag = 9;       // s8: non-zero skips straight to the handler
constexpr uint32_t kStateTier = 12;      // u8: ai_threshold_tier's result
constexpr uint32_t kStateSerial = 140;   // word: last world event serial seen
constexpr uint32_t kStateLean = 100;     // s8: kept within -40..40
constexpr uint32_t kStateTargetX = 188, kStateTargetZ = 192;  // floats
constexpr uint32_t kStateSerialClears[] = {11, 19, 60, 157, 22, 61, 21, 20};  // bytes cleared on a new serial
constexpr uint32_t kStateFreshFlag = 16;  // byte set to 1 on a new serial

// Subject record.
constexpr uint32_t kSubjectSide = 12;    // s8
constexpr uint32_t kSubjectTeam = 14;    // s8 index of the team in the context
constexpr uint32_t kSubjectAction = 68;  // u16
constexpr uint32_t kSubjectZ = 1164;     // float

// Player record.
constexpr uint32_t kPlayerHomeX = 456, kPlayerHomeZ = 460;  // floats
constexpr uint32_t kPlayerAiState = 964;    // byte: AI state code
constexpr uint32_t kPlayerNearFlag = 675;   // byte
constexpr uint32_t kPlayerZoneRecord = 628; // embedded record
constexpr uint32_t kZoneKind = 137;         // u8 of that record

// Team record.
constexpr uint32_t kTeamHalfCodeAhead = 60, kTeamHalfCodeBehind = 61;  // s8
constexpr int8_t kHalfCodeFixedX = 3;
constexpr uint32_t kTeamTargetCode = 88;    // word
constexpr uint32_t kTeamSetPieceSide = 792; // word compared with the subject's side

// Match context and records.
constexpr uint32_t kContextWorld = 4, kContextOptions = 24, kContextMatch = 52, kContextTeams = 76;
constexpr uint32_t kOptionsTeam = 8;        // u8: the team a set piece belongs to
constexpr uint32_t kMatchPhase = 16;        // s16
constexpr uint32_t kWorldMode = 0;          // s8: 2 skips the actor choice
constexpr uint32_t kWorldBallNow = 14488;   // word: the ball's current sample (x at +8)
constexpr uint32_t kWorldSerial = 14496;    // word
constexpr uint32_t kWorldFixedX = 14692;    // float
constexpr uint32_t kSampleX = 8;

constexpr uint32_t kThresholdTier = 0x0C0A236E;  // ai_threshold_tier(record, x) -> tier
constexpr uint32_t kSetTargetPos = 0x0C0C869C;   // player_set_target_pos(player, mode, value, x, z)
constexpr uint32_t kClearState = 0x0C09C840;     // player_clear_state_record(record)
constexpr uint32_t kSetSlot = 0x0C09CB96;        // player_set_action_slot(record, slot)
constexpr uint32_t kChooseActor = 0x0C09D218;    // ai_choose_actor_slot(record)
constexpr uint32_t kActionCodeLate = 0x0C09CB84; // player_target_action_code_ge_71(record)

// Handlers by slot.
constexpr uint32_t kSlotHandlers[] = {
    0x0C09D5CE,  // 0: ai_goal_guard_step
    0x0C09D7D0,  // 1: ai_slot1_step
    0x0C09DE70,  // 2: ai_defend_enter
    0x0C09E574,  // 3: ai_slot3_step
    0x0C09EB44,  // 4: ai_slot4_step
    0x0C09F104,  // 5: ai_actor_turn_step
    0x0C09F2AA,  // 6: ai_slot_set_mode7_target_behind
    0x0C09F3E0,  // 7: ai_slot7_step
    0x0C09F910,  // 8: ai_slot8_step
    0x0C09FFDE,  // 9
    0x0C0A06A0,  // 10: ai_enter_chase
    0x0C0A06DC,  // 11: ai_enter_seek
    0x0C0A0716,  // 12: ai_slot12_step
};
constexpr uint32_t kSlotCount = sizeof kSlotHandlers / sizeof kSlotHandlers[0];

constexpr int16_t kSetPiecePhase = 9;
constexpr int32_t kTargetModeHome = 1;
constexpr uint8_t kAiStateSetPiece = 7;
constexpr uint8_t kTierFar = 3;
constexpr uint8_t kZoneKindLean = 19, kZoneKindAlways = 1;
constexpr int8_t kLeanLimit = 40;

}  // namespace

// player_dispatch_action (see the file comment).
void dispatch_action(uint32_t state, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(32);  // five saved registers, two saved floats and the return address
    const uint32_t player = load<uint32_t>(state + kStatePlayer);
    const uint32_t subject = load<uint32_t>(state + kStateSubject);
    const auto world = [&] { return load<uint32_t>(ctx + kContextWorld); };
    const auto team_of_subject = [&] {
        return load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(subject + kSubjectTeam));
    };

    const float fixedX = load<float>(world() + kWorldFixedX);
    const float ballX = load<float>(load<uint32_t>(world() + kWorldBallNow) + kSampleX);
    const uint32_t halfCode = fixedX > ballX ? kTeamHalfCodeAhead : kTeamHalfCodeBehind;
    const float tierX = load<int8_t>(team_of_subject() + halfCode) == kHalfCodeFixedX
                            ? load<float>(world() + kWorldFixedX)
                            : load<float>(load<uint32_t>(world() + kWorldBallNow) + kSampleX);
    store<uint8_t>(state + kStateTier, call_game<uint8_t>(kThresholdTier, state, tierX));

    if (load<int8_t>(state + kStateFlag) == 0) {
        // A set piece of match phase 9 for the subject's team, not taken from the subject's own side: the player
        // heads home and the record keeps that point.
        if (load<int16_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPhase) == kSetPiecePhase &&
            static_cast<int32_t>(load<uint8_t>(load<uint32_t>(ctx + kContextOptions) + kOptionsTeam)) ==
                load<int8_t>(subject + kSubjectTeam) &&
            load<uint32_t>(team_of_subject() + kTeamSetPieceSide) !=
                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(subject + kSubjectSide)))) {
            const float homeZ = load<float>(player + kPlayerHomeZ);
            const float homeX = load<float>(player + kPlayerHomeX);
            const uint32_t targetCode = load<uint32_t>(team_of_subject() + kTeamTargetCode);
            call_game<void>(kSetTargetPos, player, kTargetModeHome, targetCode, homeX, homeZ);
            store<uint8_t>(player + kPlayerAiState, kAiStateSetPiece);
            store<float>(state + kStateTargetZ, homeZ);
            store<float>(state + kStateTargetX, homeX);
            return;
        }
        if (load<uint8_t>(state + kStateTier) >= kTierFar) {
            if (load<int8_t>(state + kStateSlot) != 0) {
                call_game<void>(kClearState, state);
                call_game<void>(kSetSlot, state, 0);
            }
        } else {
            if (load<uint32_t>(state + kStateSerial) != load<uint32_t>(world() + kWorldSerial)) {
                store<uint32_t>(state + kStateSerial, load<uint32_t>(world() + kWorldSerial));
                for (const uint32_t offset : kStateSerialClears) store<uint8_t>(state + offset, 0);
                store<uint8_t>(state + kStateFreshFlag, 1);
                store<uint8_t>(player + kPlayerNearFlag, 0);
            }
            if (load<int8_t>(world() + kWorldMode) != 2) call_game<void>(kChooseActor, state);
        }
    }

    const uint32_t slot = load<uint8_t>(state + kStateSlot);
    if (slot < kSlotCount) call_game<void>(kSlotHandlers[slot], state);

    // The lean byte: for zone kind 19 (and an action other than 679..681) it follows the sign of the subject's z;
    // otherwise, for zone kind 1, a late action code or one of those actions, it decays toward 0.
    const uint32_t zone = player + kPlayerZoneRecord;
    const uint32_t action = load<uint16_t>(subject + kSubjectAction);
    const bool special = action == 679 || action == 680 || action == 681;
    const auto adjust = [&](int32_t step) {
        store<int8_t>(state + kStateLean, static_cast<int8_t>(load<int8_t>(state + kStateLean) + step));
    };
    const auto increment = [&] { adjust(1); };
    const auto decrement = [&] { adjust(-1); };
    if (load<uint8_t>(zone + kZoneKind) == kZoneKindLean && !special) {
        const float z = load<float>(subject + kSubjectZ);
        if (z > 0.0f) {
            if (load<int8_t>(state + kStateLean) < kLeanLimit) increment();
        } else if (0.0f > z) {
            if (load<int8_t>(state + kStateLean) > -kLeanLimit) decrement();
        }
        return;
    }
    if (load<uint8_t>(zone + kZoneKind) != kZoneKindAlways && call_game<int32_t>(kActionCodeLate, state) != 0 &&
        !special) {
        return;
    }
    if (load<int8_t>(state + kStateLean) > 0) {
        decrement();
    } else if (load<int8_t>(state + kStateLean) < 0) {
        increment();
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09CF2C, player_dispatch_action, game::player::dispatch_action)
