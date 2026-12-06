// The lane request that starts a set piece run (player_request_lane_init_step): the player's team asks for a lane,
// and the partner (the player the team record names at +500) is sent to a point facing the player, at a distance
// that grows with the side's direction value.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {

// player_request_lane_init_step (side, player, the player's team record; on the match context): sets display mode 8
// (context +28 block, byte +204) and runs team_action_request_23_step(8) and player_init_lane_entries_alias; the
// team requests table 0C1393C0 (0C139280 when the side's options entry has kind 37) with (33, 7), gets busy bits
// 354 (+480), timer 60 (+496), and its lane bits (+508) are added to 0C2E6774; lane target byte +1 of the record at
// 0C2E65A4 (+4 when the active player index / 11 is 0) becomes 3. The partner's team then requests table 0C139300
// with (26, 7), the partner gets team request (angle from it to the player, 0) towards distance 53.5 * d - 2.5 * d
// (d = the side's direction, team +72) and 7.26, and the partner's team gets the busy bits and the player's slot
// byte (+12) at +500.
void request_lane_init(uint32_t side, uint32_t player, uint32_t playerTeam, ContextPointer context) {
    constexpr uint32_t kTeamActionStep = 0x0C0BACF8;     // team_action_request_23_step(code)
    constexpr uint32_t kInitLaneEntries = 0x0C08EADC;    // player_init_lane_entries_alias
    constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;     // player_request_action_with_bit(team, table, a, b)
    constexpr uint32_t kSetTeamRequest = 0x0C0B9710;     // player_set_team_request(player, code, a; x, z)
    constexpr uint32_t kTeamTable = 0x0C1393C0, kNoTeamTable = 0x0C139280, kPartnerTable = 0x0C139300;
    constexpr uint32_t kCtxState = 8, kCtxOptions = 12, kCtxSlotBlock = 28, kCtxTeams = 76, kCtxPlayers = 196;
    constexpr uint32_t kSlotDisplayMode = 204, kStateActive = 176;
    constexpr uint32_t kOptionsEntries = 36, kOptionsEntryBytes = 36, kEntryKind = 8;
    constexpr int8_t kNoTeam = 37;
    constexpr uint32_t kSideDirection = 72;
    constexpr uint32_t kTeamFlags = 480, kTeamTimer = 496, kTeamPartner = 500, kTeamLaneBits = 508;
    constexpr uint32_t kBusyBits = 354;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerTeam = 3328, kPlayerSlot = 12;
    constexpr uint32_t kLaneMask = 0x0C2E6774, kLaneTargets = 0x0C2E65A4, kLaneTargetByte = 1;
    constexpr int32_t kPlayersPerSide = 11;
    const float kReachScale = 0x1.ACp+5f;        // 53.5 (0x42560000)
    const float kLeanScale = 0x1.4p+1f;          // 2.5 (0x40200000)
    const float kRequestZ = 0x1.D0A3D6p+2f;      // 7.26 (0x40E851EB)

    const GuestFrame frame(32);  // r11-r13, fr14, fr15, pr and two local words
    store<uint8_t>(frame[0], static_cast<uint8_t>(side));
    store<uint32_t>(frame[4], 4 * static_cast<uint32_t>(load<uint8_t>(frame[0])));
    const float reach =
        load<float>(load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[4])) + kSideDirection) * kReachScale;
    store<uint8_t>(load<uint32_t>(context.address + kCtxSlotBlock) + kSlotDisplayMode, 8);
    call_game(kTeamActionStep, 8u);
    call_game(kInitLaneEntries);

    const uint32_t entry = load<uint32_t>(context.address + kCtxOptions) + kOptionsEntries +
                           kOptionsEntryBytes * static_cast<uint32_t>(load<uint8_t>(frame[0]));
    const uint32_t table = load<int8_t>(entry + kEntryKind) == kNoTeam ? kNoTeamTable : kTeamTable;
    call_game(kRequestWithBit, playerTeam, table, 33u, 7u);
    store<uint32_t>(playerTeam + kTeamFlags, load<uint32_t>(playerTeam + kTeamFlags) | kBusyBits);
    store<uint32_t>(playerTeam + kTeamTimer, 60);
    store<uint32_t>(kLaneMask, load<uint32_t>(kLaneMask) | load<uint16_t>(playerTeam + kTeamLaneBits));
    const int32_t group = game_div(load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateActive), kPlayersPerSide);
    const uint32_t target = load<uint32_t>(kLaneTargets + (group == 0 ? 4 : 0));
    store<uint8_t>(target + kLaneTargetByte, 3);

    const uint32_t partner = load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(playerTeam + kTeamPartner));
    const uint32_t partnerTeam = load<uint32_t>(partner + kPlayerTeam);
    const float dz = load<float>(player + kPlayerZ) - load<float>(partner + kPlayerZ);
    const float dx = load<float>(player + kPlayerX) - load<float>(partner + kPlayerX);
    const int32_t angle = static_cast<int16_t>(context_angle(context, dx, dz));
    store<uint32_t>(frame[0], static_cast<uint32_t>(angle));
    const float lean =
        -(load<float>(load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[4])) + kSideDirection) * kLeanScale);
    const float distance = reach + lean;
    call_game(kRequestWithBit, partnerTeam, kPartnerTable, 26u, 7u);
    call_game(kSetTeamRequest, partner, load<uint32_t>(frame[0]), 0u, distance, kRequestZ);
    store<uint32_t>(partnerTeam + kTeamFlags, load<uint32_t>(partnerTeam + kTeamFlags) | kBusyBits);
    store<uint32_t>(partnerTeam + kTeamPartner, static_cast<uint32_t>(load<int8_t>(player + kPlayerSlot)));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B69A4, player_request_lane_init_step, game::player::request_lane_init)
