// Player AI state handlers that the generator filed under the engine subsystem (they sit in engine_04's address
// range); they work on the same player / AI records as the player subsystem's AI code.
//
// The AI context (r14 in the original) holds the angle routine at +0, the world record at +4, a control record
// at +8 and the team's player pointers from +196.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// AI context words.
constexpr uint32_t kCtxAngleRoutine = 0;  // angle(dx, dz) -> 16-bit heading
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxControl = 8;
constexpr uint32_t kCtxPlayers = 196;     // player record pointers, indexed by the control record's word +80

constexpr uint32_t kControlPhase = 4;     // word of the control record
constexpr uint32_t kControlPlayerIndex = 80;
constexpr uint32_t kPhaseChecked = 7;     // the only phase in which the heading gaps are tested

constexpr uint32_t kWorldFlag = 14680;    // byte of the world record
constexpr uint32_t kWorldTimerRecord = 14488;  // word: record whose halfword +6 is a heading
constexpr uint32_t kTimerHeading = 6;

// Player record fields.
constexpr uint32_t kPlayerTeamSlot = 0x0C;  // s8
constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
constexpr uint32_t kPlayerAi = 0xD00;       // word: the player's AI record

// AI record fields.
constexpr uint32_t kAiHeading = 0x84;       // s16
constexpr uint32_t kAiCodeCopy = 0xA8;      // byte: receives the point code below
constexpr uint32_t kAiWordCopy = 0xAC;      // word: receives the point word below
constexpr uint32_t kAiStandFlag = 0xEC;     // u8: 1 = move without the heading tests
constexpr uint32_t kAiTimer = 0x108;        // word
constexpr uint32_t kAiPointX = 0x240, kAiPointZ = 0x244;  // the point picked by player_ai_pick_target_point
constexpr uint32_t kAiPointWord = 0x248;
constexpr uint32_t kAiPointCode = 0x24C;    // byte
constexpr uint32_t kAiSwitchResult = 0x3C4; // s8: returned when the state switch succeeds

constexpr uint32_t kSetTargetIfFree = 0x0C0E4C18;  // player_set_target_if_free(ai, team slot)
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kEvalPair = 0x0C0E3D12;         // player_pair_check_lerp_and_intersection(player, partner) -> 1 or not
constexpr uint32_t kTrySwitchState = 0x0C0E4A44;   // player_try_switch_state(ai, state) -> 1 when switched
constexpr uint32_t kEaseHeading = 0x0C0E3584;      // player_ease_heading_to_point(player, 0) -> heading
constexpr uint32_t kMoveTo = 0x0C0C86E4;           // player_move_to(ai, mode, value, flag, x, z)

constexpr int32_t kAiTimerReset = 25;
constexpr int32_t kStateFlagged = 7, kStatePaired = 5, kStateDefault = 3;
constexpr uint32_t kCodeLow = 5, kCodeHigh = 8;    // point code bands (see below)
constexpr int32_t kMoveAligned = 0, kMoveTurning = 4;
constexpr int32_t kMoveFlag = 1;
constexpr int32_t kHeadingTolerance = 16383;       // just under a quarter turn

// Gap between two 16-bit headings: the difference wrapped to 16 signed bits, its magnitude taken as 16 bits.
int32_t heading_gap(uint32_t heading, int16_t other) {
    const int32_t difference = static_cast<int16_t>(heading - static_cast<uint32_t>(static_cast<int32_t>(other)));
    return (difference >= 0 ? difference : -difference) & 0xFFFF;
}

}  // namespace

// AI state handler at 0C0DBC1E (entered through the jump stub at 0C0DBBB6): offers the player to the partner the
// control record selects, picks the frame's target point, chooses the next state (7 when the point code is low and
// the world flag is set, else 5 or 3 by sub_0c0e3d12) and, unless the state switch succeeds, moves the player
// towards the point - in mode 0 when it already faces it (both heading gaps under a quarter turn, tested only in
// phase 7 and for point codes 6..7 without the world flag or codes from 8 up), in mode 4 otherwise.
int32_t pick_point_and_move(uint32_t player, ContextPointer context) {
    GuestFrame frame(36);  // six saved registers, fr14, fr15 and the return address
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t control = load<uint32_t>(context.address + kCtxControl);
    const uint32_t partner =
        load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(control + kControlPlayerIndex));
    call_game<uint32_t>(kSetTargetIfFree, load<uint32_t>(partner + kPlayerAi),
                        static_cast<int32_t>(load<int8_t>(player + kPlayerTeamSlot)));
    call_game<uint32_t>(kPickTargetPoint, player);

    const float point_x = load<float>(ai + kAiPointX);
    const float point_z = load<float>(ai + kAiPointZ);
    const int8_t point_code = load<int8_t>(ai + kAiPointCode);
    const uint32_t code = static_cast<uint8_t>(point_code);
    store<int32_t>(ai + kAiTimer, kAiTimerReset);

    const auto world_flag_set = [&]() {
        return load<int8_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldFlag) == 1;
    };
    int32_t state;
    if (!(code > kCodeLow) && world_flag_set()) {
        state = kStateFlagged;
    } else {
        state = call_game<int32_t>(kEvalPair, player, partner) == 1 ? kStatePaired : kStateDefault;
    }
    if (call_game<int32_t>(kTrySwitchState, ai, state) == 1) return load<int8_t>(ai + kAiSwitchResult);

    const int32_t ease = call_game<int32_t>(kEaseHeading, player, 0);
    int32_t mode = kMoveAligned;
    if (load<uint8_t>(ai + kAiStandFlag) != 1) {
        const uint32_t angle_routine = load<uint32_t>(context.address + kCtxAngleRoutine);
        const float to_z = point_z - load<float>(player + kPlayerZ);
        const float to_x = point_x - load<float>(player + kPlayerX);
        const uint32_t heading =
            static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angle_routine, to_x, to_z)));
        store<int8_t>(ai + kAiCodeCopy, point_code);
        store<uint32_t>(ai + kAiWordCopy, load<uint32_t>(ai + kAiPointWord));

        bool test_gaps;
        if (code >= kCodeHigh) {
            test_gaps = true;
        } else if (!(code > kCodeLow)) {
            test_gaps = false;
        } else {
            test_gaps = !world_flag_set();
        }
        const auto phase = [&]() {
            return load<uint32_t>(load<uint32_t>(context.address + kCtxControl) + kControlPhase);
        };
        mode = kMoveTurning;
        if (test_gaps && phase() == kPhaseChecked) {
            const uint32_t timer = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldTimerRecord);
            if (heading_gap(heading, load<int16_t>(timer + kTimerHeading)) < kHeadingTolerance &&
                heading_gap(heading, load<int16_t>(ai + kAiHeading)) < kHeadingTolerance) {
                mode = kMoveAligned;
            }
        }
    }
    call_game<uint32_t>(kMoveTo, ai, mode, ease, kMoveFlag, point_x, point_z);
    return state;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0DBBB6, player_act_walk_to_ai_point_thunk, game::engine::pick_point_and_move)
