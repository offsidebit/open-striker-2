// Entry into the defensive mode (7) of an AI record {actor, partner, ...}: refreshes the AI points of the actor and
// of the opposing team's current player, flags the actor's team when that point falls in a marked class, runs the
// defensive step and marks the partner record. The context (r14) is the match context. Field meanings beyond what
// the code shows are not established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActiveSlotIndex = 0x0C09DF30;  // ai_active_slot_index(team index): -2 when the owner test fails
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kClassifyPoint = 0x0C100564;    // player_classify_point(team, x, z): class bits
constexpr uint32_t kDefendStep = 0x0C09E0C8;       // sub_0c09e0c8(record): the defensive step
constexpr uint32_t kTeamFlags = 0x0C25B750;        // words, one per team index: 1 or 2 when flagged here

// Fields of the match context.
constexpr uint32_t kContextState = 8;       // word: match state record
constexpr uint32_t kContextPhase = 52;      // word: record whose word +44 bit 0 selects the flag value
constexpr uint32_t kContextTeams = 76;      // words: team records indexed by a team index
constexpr uint32_t kContextPlayers = 196;   // words: the player records

constexpr uint32_t kStateOwner = 80, kStatePreviousOwner = 84;  // words in the match state record
constexpr uint32_t kPhaseBits = 44;                             // word in the phase record
constexpr uint32_t kTeamCurrent = 776;      // word in a team record: index of the team's current player

// Fields of the AI record.
constexpr uint32_t kRecordActor = 0;        // word: the actor's player record
constexpr uint32_t kRecordPartner = 4;      // word: a second record; its byte +964 is set to 7
constexpr uint32_t kRecordMode = 11;        // u8
constexpr uint32_t kRecordModeTimer = 16;   // byte, cleared when the mode changes
constexpr uint32_t kPartnerMode = 964;      // byte in the partner record

// Fields of a player record and of his AI record (the word at +0xD00).
constexpr uint32_t kPlayerTeamIndex = 14;   // s8: the player's team
constexpr uint32_t kPlayerOpponents = 15;   // s8: the opposing team
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;

}  // namespace

// sub_0c09de70 @0C09DE70: looks up the opposing team's current player, takes the active slot of the actor's team,
// picks the AI points of the actor and of that player, and switches the record to mode 7 (clearing +16) if it is
// not there yet. When the ball owner changed (state +80 != +84) and the slot is valid, the opponent's AI point is
// classified against the actor's team; with class bits 0x60 the team's flag word becomes 2 (phase bit 0 set) or 1.
// Then the defensive step runs and the partner record's byte +964 becomes 7.
void ai_defend_enter(uint32_t record, ContextPointer context) {
    constexpr uint8_t kModeDefend = 7;
    constexpr int32_t kNoSlot = -2;
    constexpr uint32_t kMarkedClasses = 0x60;
    constexpr uint32_t kFlagPhaseSet = 2, kFlagPhaseClear = 1;

    // Four saved registers, the return address, and two locals: the partner (+4) and the slot (+0, first the team
    // byte passed to ai_active_slot_index).
    GuestFrame frame(28);
    const uint32_t actor = load<uint32_t>(record + kRecordActor);
    store<uint32_t>(frame[4], load<uint32_t>(record + kRecordPartner));
    store<int8_t>(frame[0], load<int8_t>(actor + kPlayerTeamIndex));
    const int32_t opponents = load<int8_t>(actor + kPlayerOpponents);
    const uint32_t opponent_team =
        load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(opponents));
    const uint32_t opponent =
        load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(opponent_team + kTeamCurrent));
    const uint32_t opponent_ai = Player(opponent).team();

    const int32_t team_byte = load<int8_t>(frame[0]);
    const int32_t slot = call_game<int32_t>(kActiveSlotIndex, static_cast<uint32_t>(team_byte));
    store<int32_t>(frame[0], slot);
    call_game<void>(kPickTargetPoint, actor);
    call_game<void>(kPickTargetPoint, opponent);

    if (load<uint8_t>(record + kRecordMode) != kModeDefend) {
        store<uint8_t>(record + kRecordMode, kModeDefend);
        store<uint8_t>(record + kRecordModeTimer, 0);
    }

    const uint32_t state = load<uint32_t>(context.address + kContextState);
    if (load<uint32_t>(state + kStatePreviousOwner) != load<uint32_t>(state + kStateOwner) &&
        load<int32_t>(frame[0]) != kNoSlot) {
        const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
        const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
        const uint32_t classes = call_game<uint32_t>(kClassifyPoint, team, load<float>(opponent_ai + kAiPointX),
                                                     load<float>(opponent_ai + kAiPointZ));
        if ((classes & kMarkedClasses) != 0) {
            const uint32_t phase = load<uint32_t>(context.address + kContextPhase);
            const bool phase_set = (load<uint32_t>(phase + kPhaseBits) & 1) != 0;
            const int32_t flagged = load<int8_t>(actor + kPlayerTeamIndex);
            store<uint32_t>(kTeamFlags + 4 * static_cast<uint32_t>(flagged),
                            phase_set ? kFlagPhaseSet : kFlagPhaseClear);
        }
    }

    call_game<void>(kDefendStep, record);
    store<uint8_t>(load<uint32_t>(frame[4]) + kPartnerMode, kModeDefend);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09DE70, ai_defend_enter, game::player::ai_defend_enter)
