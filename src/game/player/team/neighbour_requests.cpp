// Action requests for the team mates around the player that holds the state.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Collects the eight team mates nearest to the state owner (player_collect_team_neighbours) and asks an action of each
// of the seven after the first, except the owner's partner (the id at +500 of the owner's team record, unless it is
// -2). A mate that is the entry the side's team record names through its byte +347 (in the table of words from +4)
// gets the action at 0x0C1397B0 and its request bit is added to the global pending mask at 0x0C2E6774. The state
// owner itself is left alone; every other mate gets one of five actions chosen by its id modulo 5.
void ai_request_neighbour_actions(ContextPointer context) {
    constexpr uint32_t kCollectNeighbours = 0x0C0E1816;  // (count, side, 0, x, z): fills the team's list at +240
    constexpr uint32_t kRequestActionWithBit = 0x0C0B5A7E;  // (player team record, action, 0, 0)
    constexpr uint32_t kPendingMask = 0x0C2E6774;
    constexpr uint32_t kCtxState = 8, kCtxTeams = 76, kCtxPlayers = 196;
    constexpr uint32_t kStateOwner = 176;
    constexpr uint32_t kPlayerSide = 14, kPlayerTeamRecord = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kTeamPartner = 500, kTeamList = 240, kTeamFirstOfSide = 347, kTeamFirstTable = 4;
    constexpr uint32_t kTeamRequestBit = 508;
    constexpr uint32_t kNeighbours = 8, kActionModulus = 5;
    constexpr uint32_t kFirstAction = 0x0C1397B0;
    constexpr uint32_t kActionTable[kActionModulus] = {0x0C139680, 0x0C139740, 0x0C1396A0, 0x0C1396C0, 0x0C1396E0};
    constexpr int32_t kNoPartner = -2;
    constexpr uint32_t kFrameBytes = 40;  // seven saved words and 12 bytes of locals
    constexpr uint32_t kOffsetSlot = 0, kCountSlot = 4, kSideSlot = 8;
    const GuestFrame frame(kFrameBytes);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t owner = load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(state + kStateOwner));
    const int32_t side = load<int8_t>(owner + kPlayerSide);
    store<uint8_t>(frame[kSideSlot], static_cast<uint8_t>(side));
    const uint32_t ownerTeam = load<uint32_t>(owner + kPlayerTeamRecord);
    const int32_t partner = static_cast<int32_t>(load<uint32_t>(ownerTeam + kTeamPartner));
    store<uint32_t>(frame[kCountSlot], kNeighbours);
    call_game(kCollectNeighbours, kNeighbours, static_cast<uint32_t>(side), 0u, load<float>(owner + kPlayerX),
              load<float>(owner + kPlayerZ));
    store<uint32_t>(frame[kOffsetSlot], 4 * load<uint8_t>(frame[kSideSlot]));

    const auto neighbours_left = [&](uint32_t index) {
        return static_cast<int32_t>(index) < static_cast<int32_t>(load<uint32_t>(frame[kCountSlot]));
    };
    for (uint32_t index = 1, listOffset = 4; neighbours_left(index); ++index, listOffset += 4) {
        const uint32_t sideTeam = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[kOffsetSlot]));
        const uint32_t mate = load<uint32_t>(sideTeam + kTeamList + listOffset);
        const uint32_t mateTeam = load<uint32_t>(load<uint32_t>(context.address + kCtxPlayers + 4 * mate) +
                                                 kPlayerTeamRecord);
        if (partner != kNoPartner && static_cast<uint32_t>(partner) == mate) continue;
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[kOffsetSlot]));
        const int32_t first = load<int8_t>(team + kTeamFirstOfSide);
        if (mate == load<uint32_t>(team + kTeamFirstTable + 4 * static_cast<uint32_t>(first))) {
            call_game(kRequestActionWithBit, mateTeam, kFirstAction, 0u, 0u);
            store<uint32_t>(kPendingMask, load<uint32_t>(kPendingMask) | load<uint16_t>(mateTeam + kTeamRequestBit));
            continue;
        }
        if (mate == load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateOwner)) continue;
        const int32_t choice = game_mod(static_cast<int32_t>(mate), static_cast<int32_t>(kActionModulus));
        const uint32_t action = choice >= 0 && choice < static_cast<int32_t>(kActionModulus)
                                    ? kActionTable[choice]
                                    : kActionTable[kActionModulus - 1];
        call_game(kRequestActionWithBit, mateTeam, action, 0u, 0u);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B6B0A, ai_request_neighbour_actions, game::player::ai_request_neighbour_actions)
