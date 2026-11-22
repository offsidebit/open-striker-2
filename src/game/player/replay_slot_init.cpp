// Per-player set-up for the goal replay and the result screens: the player's flags are cleared and its action code
// is chosen from the match phase; when the replayed goal's team flags changed, every player's parts are rebuilt.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerClearFlags = 0x0C076FE4;   // player_clear_flags(player)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;       // rand_float_abs() -> float in 0..1
constexpr uint32_t kPlayerSetupParts = 0x0C0DFB14;   // player_setup_parts(player)
constexpr uint32_t kRebuildFollowUp = 0x0C0E03A0;    // tail-called with a player record (reads the clock)

// Replay data.
constexpr uint32_t kGoalRecords = 0x0C29E1A0;        // 120-byte goal records
constexpr uint32_t kGoalRecordSize = 120;
constexpr uint32_t kCurrentGoalIndex = 0x0C29E15A;   // u8: record being replayed
constexpr uint32_t kReplayCounter = 0x0C29E15C;      // s8
constexpr uint32_t kReplayFlag = 0x0C29EC68;         // u8, cleared on every call
constexpr uint32_t kToggleFlag = 0x0C29DD1D;         // u8, flipped each time the best-goal branch reaches it
constexpr uint32_t kBestGoalOfTheDay = 0x0C2E486C;   // s16
constexpr uint32_t kReplayPoseSelector = 0x0C345FAC; // word: 0..19 picks the pose in phase 8
constexpr uint32_t kTeamFlagA = 0x0C2C023C;          // word: last value of the record's first team flag
constexpr uint32_t kTeamFlagB = 0x0C2C0240;          // word: last value of the record's second team flag
constexpr uint32_t kPartsRebuiltFlag = 0x0C2C0244;   // word, set when the parts were rebuilt

// Fields of the match context (r14).
constexpr uint32_t kContextRecord = 12;      // word: record with a byte at +10
constexpr uint32_t kContextPhase = 52;       // word: phase record (s16 +4 and s16 +16)
constexpr uint32_t kContextActionTable = 56; // words: records with a byte at +16
constexpr uint32_t kContextPlayers = 196;    // words: the 22 player records
constexpr uint32_t kPlayerCount = 22;

constexpr uint32_t kPhaseMain = 16, kPhaseSub = 4;   // s16 fields of the phase record

// Fields of the player record.
constexpr uint32_t kPlayerBusy = 92;         // u8, set to 1
constexpr uint32_t kPlayerMode = 176;        // u8, set to 11
constexpr uint32_t kPlayerActionCode = 206;  // u8: action / animation code, 255 = unset
constexpr uint32_t kPlayerAux208 = 208;      // u8
constexpr uint32_t kPlayerAux210 = 210;      // u16
constexpr uint32_t kPlayerAux212 = 212;      // u16, set to 256
constexpr uint8_t kActionUnset = 255;

// Action codes picked in phase 8 for poses 1..19 (pose 0 is a random one in 33..51).
constexpr uint8_t kPoseActions[19] = {33, 34, 35, 36, 37, 38, 39, 48, 40, 42, 43, 44, 45, 46, 41, 47, 49, 50, 51};

}  // namespace

// player_init_goal_replay_slot @0C0D2AB8: clears the player's flags, marks it busy and chooses its action code (+206):
//  * phase 15: 28/29 or 19/21 from bit 0 of (counter + 2 - a field of the replayed goal record); the lower code of
//    each pair is used when the code is still 255 (unset);
//  * other phases except 13: 14, 17, 25 or 26 in phases 1 and 5 (by the best goal of the day and the replayed
//    record's action), a pose from a table in phase 8, 20 in phase 6; codes 14/20 reset +208/+210.
// Then it stores mode 11 and 256, and if either team flag of the goal record (valid when its tag field is 37) has
// changed since last time it rebuilds the parts of all 22 players and, when a flag bit says so, tail-calls the
// follow-up routine with a player.
void player_init_goal_replay_slot(uint32_t player, ContextPointer context) {
    uint32_t follow_up_player = 0;
    {
        const SavedMacl saved_macl;
        GuestFrame frame(36);  // 6 registers, pr, macl and one local word
        const auto phase_field = [&](uint32_t field) {
            return load<int16_t>(load<uint32_t>(context.address + kContextPhase) + field);
        };
        const auto phase_main = [&]() { return phase_field(kPhaseMain); };
        const auto phase_sub = [&]() { return phase_field(kPhaseSub); };
        const auto set_code = [&](uint32_t code) {
            store<uint8_t>(player + kPlayerActionCode, static_cast<uint8_t>(code));
        };
        const auto goal_record = [&]() {
            return multiply_u16(load<uint8_t>(kCurrentGoalIndex), kGoalRecordSize) + kGoalRecords;
        };

        call_game<void>(kPlayerClearFlags, player);
        store<uint8_t>(player + kPlayerBusy, 1);
        if (phase_main() == 15) {
            const uint32_t record = goal_record();
            const uint32_t packed = load<int8_t>(load<uint32_t>(context.address + kContextRecord) + 10) == 0 ? 5 : 4101;
            const uint32_t counter = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kReplayCounter))) + 2;
            const uint32_t difference = counter - bitfield_extract_u32(record + 16, packed);
            const bool odd = (difference & 1) == 1;
            const bool unset = load<uint8_t>(player + kPlayerActionCode) == kActionUnset;
            if (odd)
                set_code(unset ? 21 : 29);
            else
                set_code(unset ? 19 : 28);
        }
        store<uint8_t>(kReplayFlag, 0);
        if (phase_main() != 13) {
            const uint8_t counter_byte = load<uint8_t>(kCurrentGoalIndex);
            const uint8_t code = load<uint8_t>(player + kPlayerActionCode);
            if (code != 14) {
                if (!(code == 20 && (counter_byte == 11 || counter_byte == 13))) {
                    store<uint8_t>(player + kPlayerAux208, 0);
                }
                store<uint16_t>(player + kPlayerAux210, 0);
            }
            const int16_t sub = phase_sub();
            if (sub == 1 || sub == 5) {
                if (load<int16_t>(kBestGoalOfTheDay) == 0 || phase_sub() == 1) {
                    set_code(14);
                } else {
                    const uint32_t record = goal_record();
                    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + kContextActionTable) +
                                                          4 * static_cast<uint32_t>(load<int16_t>(record + 28)));
                    const uint8_t action = load<uint8_t>(entry + 16);
                    if (action == 13 || action == 14) {
                        set_code(26);
                    } else {
                        const uint8_t flipped = load<uint8_t>(kToggleFlag) ^ 1;
                        store<uint8_t>(kToggleFlag, flipped);
                        set_code(flipped != 0 ? 17 : 25);
                    }
                }
            }
            if (phase_sub() == 8) {
                (void)goal_record();  // the original computes the record address here too (MACL only)
                const uint32_t selector = load<uint32_t>(kReplayPoseSelector);
                if (selector < 20) {
                    if (selector == 0) {
                        const float scaled = call_game<float>(kRandFloatAbs) * 100.0f;
                        set_code(static_cast<uint32_t>(game_mod(static_cast<int32_t>(op_ftrc(scaled)), 19)) + 33);
                    } else {
                        set_code(kPoseActions[selector - 1]);
                    }
                }
            }
            if (phase_sub() == 6) set_code(20);
        }

        store<uint8_t>(player + kPlayerMode, 11);
        store<uint16_t>(player + kPlayerAux212, 256);
        const uint32_t record = goal_record();
        uint32_t changed = 0;
        uint32_t second_flag_changed = 0;
        if (bitfield_extract_u32(record + 16, 1286) == 37) {
            const uint32_t flag = bitfield_extract_u32(record + 16, 2818) & 1;
            store<uint32_t>(frame[0], flag);
            if (flag != load<uint32_t>(kTeamFlagA)) {
                store<uint32_t>(kTeamFlagA, load<uint32_t>(frame[0]));
                changed = 1;
            }
        }
        if (bitfield_extract_u32(record + 16, 5382) == 37) {
            const uint32_t flag = bitfield_extract_u32(record + 16, 6914) & 1;
            store<uint32_t>(frame[0], flag);
            if (flag != load<uint32_t>(kTeamFlagB)) {
                store<uint32_t>(kTeamFlagB, load<uint32_t>(frame[0]));
                second_flag_changed = 1;
                changed = 1;
            }
        }
        if (changed != 1) return;
        for (uint32_t offset = 0; offset < 4 * kPlayerCount; offset += 4) {
            call_game<void>(kPlayerSetupParts, load<uint32_t>(context.address + kContextPlayers + offset));
        }
        const uint32_t first = bitfield_extract_u32(record + 16, 2818);
        const uint32_t second = bitfield_extract_u32(record + 16, 6914);
        if (((first | second) & 2) != 2) return;
        store<uint32_t>(kPartsRebuiltFlag, 1);
        const uint32_t index = multiply_32(11, second_flag_changed) + 10;
        follow_up_player = load<uint32_t>(context.address + kContextPlayers + 4 * index);
    }
    tail_call_game<void>(kRebuildFollowUp, follow_up_player);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0D2AB8, player_init_goal_replay_slot, game::player::player_init_goal_replay_slot)
