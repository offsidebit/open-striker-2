// An AI state step that sends a player to a point on its team's line. Always reports state 7.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;       // player_set_target_pos(record, force, heading, x, z)
constexpr uint32_t kAnimKeyDispatch = 0x0C0ED614;    // anim_key_dispatch(record, player, word, 2, &kind)
constexpr uint32_t kZoneValueRel = 0x0C0E6E88;       // player_zone_value_rel(player, angle) -> zone byte
constexpr uint32_t kResolveActionWord = 0x0C0616AE;  // ai_pipeline_resolve_action_word(...)
constexpr uint32_t kApplyAction = 0x0C061078;        // ai_pipeline_apply_action(record, player, source, out, fr4)

constexpr uint32_t kBitSource = 0x0C1411A4;          // byte/halfword source of the packed action word
constexpr uint32_t kActionSource = 0x0C12BE14;       // third argument of the apply stage

// Fields of the match context (r14).
constexpr uint32_t kContextAngleRoutine = 0;   // word: math_atan2_fixed(fr4, fr5) -> 16-bit angle
constexpr uint32_t kContextPhase = 52;         // word: record with a word at +36 (a match timer)
constexpr uint32_t kContextActionTable = 56;   // words: action records with a byte at +16/+17
constexpr uint32_t kContextTeams = 76;         // words: team records

// Fields of a player record.
constexpr uint32_t kPlayerFlags = 24;          // word
constexpr uint32_t kPlayerHeading = 44;        // word
constexpr uint32_t kPlayerAction = 68;         // s16: index into the context's action table
constexpr uint32_t kPlayerTeamIndex = 14;      // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;        // word: record whose +628 area is passed to the action pipeline
constexpr uint32_t kStateArea = 628;

constexpr uint32_t kActionKind = 17;           // u8 of the action record
constexpr uint32_t kTimerField = 36;           // word in the phase record
constexpr uint32_t kTeamLineScale = 76;        // float of a team record
constexpr uint8_t kKindNoMove = 16;
constexpr int16_t kActionHold = 615;
constexpr int32_t kTimerLow = 60, kTimerHigh = 100;
constexpr uint32_t kFlagsSet = 0x50;
constexpr uint32_t kForceMove = 1;
constexpr float kLineBehind = -34.0f;
constexpr float kLineFactor = 10.0f;
constexpr int32_t kStateResult = 7;

// The original keeps fr14/fr15 as constants and saves them around its body.
class SavedLineConstants {
public:
    SavedLineConstants() : fr14_(g_cpu.fr.u[14]), fr15_(g_cpu.fr.u[15]) {
        g_cpu.fr.f[14] = kLineBehind;
        g_cpu.fr.f[15] = kLineFactor;
    }
    ~SavedLineConstants() {
        g_cpu.fr.u[14] = fr14_;
        g_cpu.fr.u[15] = fr15_;
    }
    SavedLineConstants(const SavedLineConstants&) = delete;
    SavedLineConstants& operator=(const SavedLineConstants&) = delete;

private:
    uint32_t fr14_, fr15_;
};

}  // namespace

// player_hold_line_step @0C0DB4DC: a player whose action record has kind 16 stays where it is (the common tail below).
// Otherwise, while the match timer is between 60 and 100 (exclusive) and the action is not 615, the player is
// sent toward (team line * 10, -34 behind its own z) with the angle from its position, after running the
// action-key dispatch and the zone lookup and resolving its action word. When the timer is past 100 the packed
// action word is built from the data at 0C1411A4 and applied, then the player is sent to (team line * 10, -34).
// Every other case - and the tail of the two above - sends it to its own position with its own heading, unless
// the action is 615. The result is always 7.
int32_t player_hold_line_step(uint32_t player, ContextPointer context) {
    SavedLineConstants constants;
    GuestFrame frame(52);  // 8 registers, pr and 16 bytes of locals
    const uint32_t state = load<uint32_t>(player + kPlayerState);
    const int16_t action_index = load<int16_t>(player + kPlayerAction);
    const uint32_t action = load<uint32_t>(load<uint32_t>(context.address + kContextActionTable) +
                                           4 * static_cast<uint32_t>(static_cast<int32_t>(action_index)));
    const auto timer = [&]() {
        return static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kContextPhase) + kTimerField));
    };
    const auto team_line = [&]() {
        const uint32_t team = load<uint32_t>(context.address + kContextTeams +
                                             4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamIndex)));
        return load<float>(team + kTeamLineScale);
    };
    const auto hold_position = [&]() {
        if (load<int16_t>(player + kPlayerAction) == kActionHold) return;
        call_game<void>(kSetTargetPos, state, kForceMove, load<uint32_t>(player + kPlayerHeading),
                        load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    };

    if (load<uint8_t>(action + kActionKind) == kKindNoMove) {
        hold_position();
        return kStateResult;
    }
    if (action_index != kActionHold && timer() > kTimerLow && timer() < kTimerHigh) {
        // Approach: the angle from the player's position to the team's line point.
        const uint32_t area = state + kStateArea;
        store<uint8_t>(frame[0], 0);
        const float behind = -load<float>(player + kPlayerZ) + kLineBehind;
        const float ahead = team_line() * kLineFactor;
        const uint32_t angle_routine = load<uint32_t>(context.address + kContextAngleRoutine);
        const int32_t angle = static_cast<int16_t>(call_game<int32_t>(
            angle_routine, ahead - load<float>(player + kPlayerX), behind));
        const uint32_t heading = static_cast<uint32_t>(angle) & 0xFFFF;
        {
            PushedWords kind_pointer{frame[0]};  // the fifth argument of the next calls, and a word the original keeps
            const uint32_t dispatched = call_game<uint32_t>(kAnimKeyDispatch, area, player, load<uint32_t>(area), 2u);
            store<uint32_t>(frame[4], dispatched);
            store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kFlagsSet);
            const uint32_t zone = call_game<uint32_t>(kZoneValueRel, player, heading);
            store<uint8_t>(frame[8], static_cast<uint8_t>(zone));
            store<uint8_t>(frame[9], 0);
            const uint32_t kind_word = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(frame[0])));
            PushedWords arguments{kind_word, 2, frame[8]};
            call_game<void>(kResolveActionWord, area, player, frame[12], load<uint32_t>(frame[4]));
        }
        call_game<void>(kSetTargetPos, state, kForceMove, heading, load<float>(player + kPlayerX),
                        load<float>(player + kPlayerZ));
        return kStateResult;
    }

    if (load<uint8_t>(action + kActionKind) == kKindNoMove) {
        hold_position();
        return kStateResult;
    }
    if (load<int16_t>(player + kPlayerAction) == kActionHold) return kStateResult;
    if (timer() <= kTimerHigh) {
        hold_position();
        return kStateResult;
    }

    // Past the upper timer limit: build the packed action word in frame[12] and apply it.
    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kFlagsSet);
    bitfield_store_u16(frame[12], 10, bitfield_extract_s16(kBitSource, 10));
    bitfield_store_u16(frame[12], 2565, bitfield_extract_s16(kBitSource, 2565));
    bitfield_store_u16(frame[12], 3841, static_cast<uint32_t>(load<int8_t>(kBitSource)) & 1);
    {
        PushedWords arguments{1, 0, 0, 1};
        // fr4 is whatever the caller left in it: the original never sets it on this path.
        call_game<void>(kApplyAction, state + kStateArea, player, kActionSource, frame[12]);
    }
    call_game<void>(kSetTargetPos, state, kForceMove, load<uint32_t>(player + kPlayerHeading),
                    team_line() * kLineFactor, kLineBehind);
    return kStateResult;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DB4DC, player_hold_line_step, game::player::player_hold_line_step)
