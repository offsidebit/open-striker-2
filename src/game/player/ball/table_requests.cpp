// Action requests reached only through the request table at 0C139F74, by the code of the restart or set piece: the
// player who takes it asks for its own action, and some codes place or alert the nearest team mates too.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/ball/functions.h"
#include "player/functions.h"
#include "player/team/functions.h"

namespace vs2::game::player {
namespace {

// Request records.
constexpr uint32_t kRequestPair = 0x0C138BC0;
constexpr uint32_t kRequestTurned = 0x0C138C50;
constexpr uint32_t kRequestLineUp = 0x0C138F50;
constexpr uint32_t kRequestNearTouch = 0x0C139640;
constexpr uint32_t kRequestRotation = 0x0C139F60;  // five pointers to request records

// Fields of the match context (r14).
constexpr uint32_t kContextPhase = 52;     // word: phase record
constexpr uint32_t kContextTeams = 76;     // words: team records
constexpr uint32_t kContextPlayers = 196;  // words: player records
constexpr uint32_t kPhaseCounter = 44;     // word: picks the request of the rotation

// Fields of the team record.
constexpr uint32_t kTeamDirection = 72;    // float: the side the team attacks
constexpr uint32_t kTeamAbsent = 124;      // s8: players missing from the team
constexpr uint32_t kTeamNeighbours = 240;  // words: player indices nearest to the asked point, itself first

// Fields of a player and of its request record.
constexpr uint32_t kPlayerNumber = 12;  // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerRecord = 3328;    // word
constexpr uint32_t kRecordAnimFlags = 480;  // word

constexpr int32_t kOutfieldPlayers = 10;

uint32_t team_record(ContextPointer context, uint32_t team) {
    return load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint8_t>(team));
}

// Players of the team that can be asked: ten less the missing ones.
int32_t mates_to_ask(ContextPointer context, uint32_t team) {
    return kOutfieldPlayers - load<int8_t>(team_record(context, team) + kTeamAbsent);
}

void collect_neighbours(int32_t count, uint32_t team, uint32_t player) {
    call::player_collect_team_neighbours(count, static_cast<int32_t>(static_cast<int8_t>(team)), 1u,
              load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
}

uint32_t neighbour(ContextPointer context, uint32_t team, int32_t position) {
    return load<uint32_t>(team_record(context, team) + kTeamNeighbours + 4 * static_cast<uint32_t>(position));
}

uint32_t player_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kContextPlayers + 4 * index);
}

}  // namespace

// player_request_action_pair_step @0C0B6518: the taker's request, then parameter 27 for every other neighbour.
void request_pair(uint32_t team, uint32_t player, uint32_t record, ContextPointer context) {
    {
        const GuestFrame frame(40);  // six registers, fr15, pr and 8 bytes of locals
        const int32_t count = mates_to_ask(context, team);
        call::player_request_action_with_bit(record, kRequestPair, 32u, 0u);
        call::player_set_pending_action(0u, 120u, 0.0f, 0.0f);
        collect_neighbours(count, team, player);
        for (int32_t position = 1; position < count; ++position) {
            const uint32_t index = neighbour(context, team, position);
            if (index == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)))) continue;
            call::ball_set_action_request(load<uint32_t>(player_at(context, index) + kPlayerRecord), 0u, 27u, 3u);
        }
    }
    call::ball_set_action_request_record.tail();
}

// player_request_action_flag_step @0C0B65E6: the taker's request with the pending action turned half a circle.
void request_turned(uint32_t /*team*/, uint32_t /*player*/, uint32_t record) {
    {
        const GuestFrame frame(12);  // fr15, pr and the record
        call::player_request_action_with_bit(record, kRequestTurned, 0u, 6u);
    }
    call::player_set_pending_action.tail(32768u, 10u, 0.0f, 0.0f);
}

// player_request_struct_copy_b_step @0C0B6662: one of five requests, by the phase record's counter; the action is
// pending on the middle line, 4 units ahead of the player.
void request_rotation(uint32_t /*team*/, uint32_t player, uint32_t record, ContextPointer context) {
    const GuestFrame frame(32);  // pr, the two arguments and the copied table
    store<uint32_t>(frame[0], player);
    store<uint32_t>(frame[4], record);
    for (uint32_t offset = 0; offset < 20; offset += 4) {
        store<uint32_t>(frame[8 + offset], load<uint32_t>(kRequestRotation + offset));
    }
    // A negative counter would read the arguments below the copy, as the original does.
    const int32_t pick = game_mod(load<int32_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCounter), 5);
    call::player_request_action_with_bit(record, load<uint32_t>(frame[8] + 4 * static_cast<uint32_t>(pick)), 31u, 6u);
    call::player_set_pending_action(0u, 60u, 0.0f, load<float>(player + kPlayerZ) + 4.0f);
}

// player_team_request_step @0C0B66F0: the taker and all its team mates ask for the same action; the mates line up,
// each a step to the side of the one before and 2 units further out.
void request_line_up(uint32_t team, uint32_t player, uint32_t record, ContextPointer context) {
    constexpr float kLineZ = 0x1.419998p+4f;  // game value 20.0999985 (0x41A0CCCC)
    const GuestFrame frame(56);               // six registers, fr12..fr15, pr and 12 bytes of locals
    float x = load<float>(player + kPlayerX);
    const int32_t count = mates_to_ask(context, team);
    call::player_request_action_with_bit(record, kRequestLineUp, 26u, 6u);
    call::player_set_pending_action(0u, 200u, x, kLineZ);
    store<uint32_t>(record + kRecordAnimFlags, load<uint32_t>(record + kRecordAnimFlags) | 6);
    collect_neighbours(count, team, player);
    for (int32_t position = 1; position < count; ++position) {
        const uint32_t mate = player_at(context, neighbour(context, team, position));
        const uint32_t mateRecord = load<uint32_t>(mate + kPlayerRecord);
        call::player_request_action_with_bit(mateRecord, kRequestLineUp, 26u, 6u);
        // The original compares x with 0 here and steps the same way on both sides.
        x += -1.0f;
        call::player_set_team_request(mate, 0u, 5u, x, static_cast<float>(position) * 2.0f + kLineZ);
        store<uint32_t>(mateRecord + kRecordAnimFlags, load<uint32_t>(mateRecord + kRecordAnimFlags) | 34);
    }
}

// player_request_table_value_8 @0C0B6F60: the taker's request, pending near the touch line of the side it attacks.
void request_near_touch(uint32_t team, uint32_t /*player*/, uint32_t record, ContextPointer context) {
    float x;
    {
        const GuestFrame frame(12);  // pr and 8 bytes of locals
        call::player_request_action_with_bit(record, kRequestNearTouch, 26u, 8u);
        x = load<float>(team_record(context, team) + kTeamDirection) * 52.0f;
    }
    call::player_set_pending_action.tail(0u, 0u, x, 33.5f);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B6518, player_request_action_pair_step, game::player::request_pair)
VS2_GAME_FUNCTION(0x0C0B65E6, player_request_action_flag_step, game::player::request_turned)
VS2_GAME_FUNCTION(0x0C0B6662, player_request_struct_copy_b_step, game::player::request_rotation)
VS2_GAME_FUNCTION(0x0C0B66F0, player_team_request_step, game::player::request_line_up)
VS2_GAME_FUNCTION(0x0C0B6F60, player_request_table_value_8, game::player::request_near_touch)
