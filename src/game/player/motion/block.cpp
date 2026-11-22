// A player's motion block: a record of words that the motion code restarts from two parameters (+44 and +48).
// What most fields mean is not established; they are named by offset. -2 is the "unset" marker the block uses
// for its slots, -1 for the word at +180.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kUnset = -2;

class MotionBlock : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set(uint32_t offset, int32_t value) const { store<int32_t>(at(offset), value); }
    void set_byte(uint32_t offset, int8_t value) const { store<int8_t>(at(offset), value); }
    int32_t get(uint32_t offset) const { return load<int32_t>(at(offset)); }
    int8_t get_byte(uint32_t offset) const { return load<int8_t>(at(offset)); }

    static constexpr uint32_t kState = 0;       // word: 2 after initialisation
    static constexpr uint32_t kParamA = 44;     // word: first parameter, copied to +52, +88, +32, +28
    static constexpr uint32_t kParamB = 48;     // word: second parameter, copied to +104, +40, +36
    static constexpr uint32_t kCopyA = 88;      // word: copy of the first parameter (re-read for the scaled value)
    static constexpr uint32_t kScaledA = 80;    // word: 11 * first parameter + 10 (also stored at +24)
    static constexpr uint32_t kSlotA = 120;     // word: saved to +140 by the reset
    static constexpr uint32_t kSlotB = 124;     // word: saved to +144 by the reset
    static constexpr uint32_t kFlag = 136;      // byte: saved to +148 by the reset
};

constexpr uint32_t kInitMotionBlock = 0x0C095B16;  // player_init_motion_block(block)

}  // namespace

// player_init_motion_block @0C095B16: restarts the block from its two parameters: state 2, every slot unset, counters zero.
// The original's multiply saves and restores MACL.
void init_motion_block(uint32_t address) {
    constexpr int32_t kInitialState = 2;
    constexpr int32_t kScale = 11, kBias = 10;
    const MotionBlock block(address);
    block.set(MotionBlock::kState, kInitialState);
    block.set(4, 0);
    const int32_t paramA = block.get(MotionBlock::kParamA);
    for (const uint32_t offset : {52u, 88u, 32u, 28u}) block.set(offset, paramA);
    const int32_t paramB = block.get(MotionBlock::kParamB);
    for (const uint32_t offset : {104u, 40u, 36u}) block.set(offset, paramB);
    for (const uint32_t offset : {172u, 224u, 200u, 196u, 192u, 188u, 176u, 76u, 68u, 64u, 60u}) {
        block.set(offset, kUnset);
    }
    block.set(180, -1);
    for (const uint32_t offset : {8u, 16u, 12u, 20u}) block.set(offset, kUnset);
    const int32_t scaled = static_cast<int32_t>(static_cast<uint32_t>(block.get(MotionBlock::kCopyA)) * kScale + kBias);
    block.set(MotionBlock::kScaledA, scaled);
    block.set(24, scaled);
    block.set(92, kUnset);
    block.set(84, kUnset);
    for (const uint32_t offset : {100u, 96u, 228u, 72u, 232u, 168u, 56u, 216u}) block.set(offset, 0);
    block.set_byte(244, 0);
    block.set(248, 0);
    block.set_byte(245, kUnset);
    block.set(128, kUnset);
    block.set(MotionBlock::kSlotB, kUnset);
    block.set(108, 0);
    block.set(132, 0);
    block.set(MotionBlock::kSlotA, kUnset);
    block.set_byte(MotionBlock::kFlag, 0);
    store<float>(address + 208, 0.0f);
    block.set(212, 0);
    block.set(220, 0);
}

// player_reset_motion_block @0C095AC4: resets the parameters (0 and 1) and a few counters, restarts the block, and keeps a copy
// of its two slots and flag at +140, +144 and +148.
void reset_motion_block(uint32_t address) {
    const MotionBlock block(address);
    block.set(MotionBlock::kParamA, 0);
    block.set(88, 0);
    block.set(MotionBlock::kParamB, 1);
    block.set(104, 1);
    block.set(MotionBlock::kSlotA, kUnset);
    block.set(184, 0);
    block.set(152, 0);
    block.set(164, 0);
    block.set_byte(156, 0);
    block.set(160, 1);
    {
        GuestFrame frame(8);  // one saved register and the return address
        call_game<void>(kInitMotionBlock, address);
    }
    block.set(140, block.get(MotionBlock::kSlotA));
    block.set(144, block.get(MotionBlock::kSlotB));
    block.set_byte(148, block.get_byte(MotionBlock::kFlag));
}

namespace {

constexpr uint32_t kContextTeam = 24;  // word: team record passed to the action routines
constexpr uint32_t kContextMatch = 52;  // word: match record; its s16 at +16 is the match phase
constexpr uint32_t kContextSlots = 76;  // one word per slot record (two)
constexpr uint32_t kContextPlayers = 196;  // one word per player (22)
constexpr uint32_t kSlotRecordsBytes = 8;
constexpr uint32_t kPlayersBytes = 88;
constexpr uint32_t kSlotPending = 808;  // word in a slot record
constexpr uint32_t kPlayerSub = 3328;  // word in a player: sub-record
constexpr uint32_t kSubFlag = 185;  // byte in the sub-record: 0 in phase 5, else 1

constexpr uint32_t kSelectSlotA = 0x0C0EF26A;  // player_select_slot_team_0(team, slot)
constexpr uint32_t kSelectSlotB = 0x0C0EF2A0;  // player_select_slot_team_1(team, slot)
constexpr uint32_t kClearSlotArrays = 0x0C0F295C;  // team_clear_slot_arrays(team)
constexpr uint32_t kBeginAction = 0x0C0EF2C2;  // player_reset_and_pair_all(team)
constexpr uint32_t kActionUpdate = 0x0C0EF78C;  // player_set_piece_setup_second_kind(team)
constexpr uint32_t kActionResolve = 0x0C0EFBF4;  // player_set_piece_setup(team)
constexpr uint32_t kActionDispatch = 0x0C0F00C8;  // set_piece_setup_corner(team)
constexpr uint32_t kAllActions = 0x0C0F2A88;  // set_piece_update_actions(team)
constexpr uint32_t kSetPieceAction = 0x0C0F441E;  // 0c0f441e(team)

uint32_t team_record(ContextPointer context) { return load<uint32_t>(context.address + kContextTeam); }
int16_t match_phase(ContextPointer context) {
    return load<int16_t>(load<uint32_t>(context.address + kContextMatch) + 16);
}

}  // namespace

// player_start_block_action @0C095BF4: restarts the block and starts the action of the current match phase: both of the team's
// slots are selected from the block's parameters, the slots' pending words cleared, every player's flag +185 set
// (cleared in phase 5), and the phase's action routine run; the action kind goes to +156 (0 when the phase has no
// action), and +164/+160 restart at 600 and 2.
void start_block_action(uint32_t address, ContextPointer context) {
    constexpr int16_t kFlagClearPhase = 5;
    const MotionBlock block(address);
    GuestFrame frame(16);  // three saved registers and the return address
    call_game<void>(kInitMotionBlock, address);
    call_game<void>(kSelectSlotA, team_record(context), block.get(MotionBlock::kParamA));
    call_game<void>(kSelectSlotB, team_record(context), block.get(MotionBlock::kParamB));
    block.set(152, 1);
    for (uint32_t offset = 0; offset < kSlotRecordsBytes; offset += 4) {
        store<uint32_t>(load<uint32_t>(context.address + kContextSlots + offset) + kSlotPending, 0);
    }
    const uint8_t flag = match_phase(context) == kFlagClearPhase ? 0 : 1;
    for (uint32_t offset = 0; offset < kPlayersBytes; offset += 4) {
        const uint32_t player = load<uint32_t>(context.address + kContextPlayers + offset);
        store<uint8_t>(load<uint32_t>(player + kPlayerSub) + kSubFlag, flag);
    }
    call_game<void>(kClearSlotArrays, team_record(context));

    int8_t kind;
    switch (match_phase(context)) {
        case 0:
        case 1:
        case 23:
            block.set(184, 0);
            call_game<void>(kBeginAction, team_record(context));
            kind = 1;
            break;
        case 3:
            call_game<void>(kActionUpdate, team_record(context));
            kind = 2;
            break;
        case 4:
            call_game<void>(kActionResolve, team_record(context));
            kind = 5;
            break;
        case 5:
            call_game<void>(kActionDispatch, team_record(context));
            kind = 4;
            break;
        case 7:
            call_game<void>(kAllActions, team_record(context));
            kind = 3;
            break;
        case 8:
        case 9:
            call_game<void>(kSetPieceAction, team_record(context));
            kind = 7;
            break;
        default: kind = 0; break;
    }
    block.set_byte(156, kind);
    block.set(164, 600);
    block.set(160, 2);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C095BF4, player_start_block_action, game::player::start_block_action)
VS2_GAME_FUNCTION(0x0C095AC4, player_reset_motion_block, game::player::reset_motion_block)
VS2_GAME_FUNCTION(0x0C095B16, player_init_motion_block, game::player::init_motion_block)
