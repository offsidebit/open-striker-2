// Choosing a team mate as the partner of a player and requesting the actions for both of them.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCollectTeamNeighbours = 0x0C0E1816;  // player_collect_team_neighbours(count, team, mode, x, z)
constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;         // player_request_action_with_bit(player, request, p, flags)
constexpr uint32_t kSetPendingAction = 0x0C0B96DC;       // player_set_pending_action(angle code, 0, x, z)
constexpr uint32_t kSetTeamRequest = 0x0C0B9710;         // player_set_team_request(player, angle, 0, x, z)
constexpr uint32_t kRequestNeighbourActions = 0x0C0B6B0A;  // ai_request_neighbour_actions()

constexpr uint32_t kRequestPartner = 0x0C1397D0;         // request records
constexpr uint32_t kRequestPartnerRecord = 0x0C139840;
constexpr uint32_t kRequestFirstMate = 0x0C1397B0;
constexpr uint32_t kPendingMask = 0x0C2E6774;            // word: or of the players' request bits

// Fields of the match context (r14).
constexpr uint32_t kContextAngleRoutine = 0;   // word: math_atan2_fixed(fr4, fr5) -> 16-bit angle
constexpr uint32_t kContextOwner = 8;          // word: record with a word at +176
constexpr uint32_t kContextPhase = 52;         // word: phase record, a word at +32 is cleared when no partner
constexpr uint32_t kContextTeams = 76;         // words: team records
constexpr uint32_t kContextPlayers = 196;      // words: player records

// Fields of the team record.
constexpr uint32_t kTeamPlayers = 4;           // words
constexpr uint32_t kTeamNeighbours = 240;      // words: player indices nearest to the asked point
constexpr uint32_t kTeamLeaderSlot = 347;      // s8: index into the player list

// Fields of a player record.
constexpr uint32_t kPlayerKind = 13;           // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerRecord = 3328;       // word: record with the partner index (+500) and request bits (+508)
constexpr uint32_t kRecordPartner = 500;       // word
constexpr uint32_t kRecordRequestBits = 508;   // u16
constexpr uint32_t kOwnerWord = 176;

constexpr uint32_t kNeighbourCount = 7;
constexpr float kTinySquared = 0x1.ad7f28p-24f;  // game value 9.9999994e-08 (0x33D6BF94)
constexpr float kMinimumDistance = 6.0f;
constexpr float kWeightNear = 0x1.333332p+2f;    // game value 4.7999997 (0x40999999)
constexpr float kWeightFar = 0x1.999998p-3f;     // game value 0.19999999 (0x3E4CCCCC)
constexpr float kWeightSum = 5.0f;
constexpr uint32_t kPartnerParameter = 26, kPartnerFlags = 7;
constexpr uint32_t kAngleOffset = 32768;
constexpr int32_t kPlayerTotal = 22;

}  // namespace

// player_request_partner_actions @0C0B6D20: `player` (r5, a player record) asks for a partner among the five farthest of its team's
// seven nearest team mates: the last one that is more than 6 away and has a larger |x| than the player is stored as
// the partner index at +500 of `request` (r6). Without a valid partner the phase record's word +32 is cleared and
// nothing else happens. Otherwise the partner and the requester get action requests, the pending action and the team
// request are filled with the point 96% of the way to the player from the partner (weights 4.8 and 0.2), the owner
// word is stored in the partner's record, the team's first mate asks too when the team leader is not the owner, the
// neighbour requests run and the request bits are added to the pending mask.
void player_request_partner_actions(uint32_t team_index, uint32_t player, uint32_t request, ContextPointer context) {
    // The original keeps fr13..fr15 as constants and restores them on return.
    struct SavedFloats {
        uint32_t fr13 = g_cpu.fr.u[13], fr14 = g_cpu.fr.u[14], fr15 = g_cpu.fr.u[15];
        ~SavedFloats() {
            g_cpu.fr.u[13] = fr13;
            g_cpu.fr.u[14] = fr14;
            g_cpu.fr.u[15] = fr15;
        }
    } saved_floats;
    GuestFrame frame(44);  // 5 registers, 3 floats, pr and 8 bytes of locals
    store<uint8_t>(frame[0], static_cast<uint8_t>(team_index));
    const auto team_record = [&](uint32_t offset) { return load<uint32_t>(context.address + kContextTeams + offset); };

    call_game<void>(kCollectTeamNeighbours, kNeighbourCount,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(frame[0]))), 1u,
                    load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    const uint32_t team_offset = 4 * static_cast<uint32_t>(load<uint8_t>(frame[0]));
    for (uint32_t slot = 24; slot > 4; slot -= 4) {
        const uint32_t index = load<uint32_t>(team_record(team_offset) + kTeamNeighbours + slot);
        const uint32_t mate = load<uint32_t>(context.address + kContextPlayers + 4 * index);
        const float dx = load<float>(mate + kPlayerX) - load<float>(player + kPlayerX);
        const float dz = load<float>(mate + kPlayerZ) - load<float>(player + kPlayerZ);
        const float squared = dx * dx + dz * dz;
        const float distance = kTinySquared > squared ? 0.0f : std::sqrt(squared);
        if (distance > kMinimumDistance &&
            std::fabs(load<float>(player + kPlayerX)) > std::fabs(load<float>(mate + kPlayerX))) {
            store<uint32_t>(request + kRecordPartner, index);
        }
    }

    const int32_t partner = static_cast<int32_t>(load<uint32_t>(request + kRecordPartner));
    if (partner < 0 || partner >= kPlayerTotal) {
        store<uint32_t>(load<uint32_t>(context.address + kContextPhase) + 32, 0);
        return;
    }
    const uint32_t mate = load<uint32_t>(context.address + kContextPlayers + 4 * static_cast<uint32_t>(partner));
    const uint32_t mate_record = load<uint32_t>(mate + kPlayerRecord);
    const uint32_t angle_routine = load<uint32_t>(context.address + kContextAngleRoutine);
    const int32_t angle = static_cast<int16_t>(
        call_game<int32_t>(angle_routine, load<float>(player + kPlayerX) - load<float>(mate + kPlayerX),
                           load<float>(player + kPlayerZ) - load<float>(mate + kPlayerZ)));
    store<uint16_t>(frame[4], static_cast<uint16_t>(angle));
    call_game<void>(kRequestWithBit, request, kRequestPartner, kPartnerParameter, kPartnerFlags);
    call_game<void>(kRequestWithBit, mate_record, kRequestPartnerRecord, kPartnerParameter, kPartnerFlags);

    g_cpu.fr.f[13] = kWeightFar;
    g_cpu.fr.f[14] = kWeightSum;
    g_cpu.fr.f[15] = kWeightNear;
    const auto blend = [&](uint32_t offset) {
        return (kWeightNear * load<float>(player + offset) + load<float>(mate + offset) * kWeightFar) / kWeightSum;
    };
    const uint32_t angle16 = load<uint16_t>(frame[4]);
    store<uint32_t>(frame[0], angle16);
    call_game<void>(kSetPendingAction, angle16 + kAngleOffset, 0u, blend(kPlayerX), blend(kPlayerZ));
    call_game<void>(kSetTeamRequest, mate, load<uint32_t>(frame[0]), 0u, blend(kPlayerX), blend(kPlayerZ));
    const auto owner_word = [&]() {
        return load<uint32_t>(load<uint32_t>(context.address + kContextOwner) + kOwnerWord);
    };
    store<uint32_t>(mate_record + kRecordPartner, owner_word());

    if (load<int8_t>(mate + kPlayerKind) != 0) {
        const uint32_t team = team_record(team_offset);
        const uint32_t leader_slot = static_cast<uint32_t>(load<int8_t>(team + kTeamLeaderSlot));
        const uint32_t leader = load<uint32_t>(team + kTeamPlayers + 4 * leader_slot);
        if (leader != owner_word()) {
            const uint32_t first = load<uint32_t>(context.address + kContextPlayers +
                                                  4 * load<uint32_t>(team_record(team_offset) + kTeamPlayers));
            call_game<void>(kRequestWithBit, load<uint32_t>(first + kPlayerRecord), kRequestFirstMate, 0u, 0u);
        }
    }
    call_game<void>(kRequestNeighbourActions);
    store<uint32_t>(kPendingMask, load<uint32_t>(kPendingMask) | load<uint16_t>(request + kRecordRequestBits));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B6D20, player_request_partner_actions, game::player::player_request_partner_actions)
