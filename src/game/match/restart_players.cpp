// Putting the 22 players back to their start state for a restart: both teams' markers and every player's pose,
// record, state clip and event set-up are reset, then the positions saved before the restart are restored and a new
// event track begins at the saved ball position.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kTeamResetMarkers = 0x0C0FD7CE;     // team_reset_markers(team)
constexpr uint32_t kPoseRecordInit = 0x0C0DA3DC;       // player_pose_record_init(player)
constexpr uint32_t kPlayerResetFull = 0x0C0E537E;      // player_reset_full(team record, side)
constexpr uint32_t kStartStateClip = 0x0C0E0234;       // player_start_state_clip(player)
constexpr uint32_t kEventMode1Setup = 0x0C0E56CE;      // ai_event_mode1_setup(team record)
constexpr uint32_t kBeginEventTrack = 0x0C070E30;      // match_begin_event_track(world, x, y, z)

// Fields of the match context (r14).
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextTeams = 76;     // two words
constexpr uint32_t kContextPlayers = 196;  // 22 words
constexpr uint32_t kTeamCount = 2, kPlayerCount = 22;

// A team record lists the indices of its 11 players from +4.
constexpr uint32_t kTeamPlayers = 4, kTeamPlayersEnd = 48;
// Player records.
constexpr uint32_t kPlayerSide = 12;          // s8
constexpr uint32_t kPlayerAngle = 44;         // word
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats
constexpr uint32_t kPlayerTeamRecord = 3328;  // word

// What copy_side_byte_to_slot (match_small_steps.cpp) saved: 22 (x, z) pairs, 22 angles and the ball's x and z.
constexpr uint32_t kSavedAngles = 0x0C2E4738;
constexpr uint32_t kSavedPositions = 0x0C2E4764;
constexpr uint32_t kSavedBallX = 0x0C2E4814, kSavedBallZ = 0x0C2E4818;
constexpr float kTrackHeight = 0x1.d3458cp-4f;   // 0.11408 (0x3DE9A2C6)

}  // namespace

// match_player_reset_and_event_setup @0C0C8550: for both teams, team_reset_markers, then for each of its 11 players
// player_pose_record_init, player_reset_full (with the player's side), player_start_state_clip and
// ai_event_mode1_setup; then the saved positions and angles go back to the 22 players and match_begin_event_track
// starts at the saved ball position (a tail jump).
void reset_players_for_restart(ContextPointer context) {
    const uint32_t ctx = context.address;
    {
        GuestFrame frame(28);   // saved r8..r13 and pr
        for (uint32_t teamIndex = 0;;) {
            const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * teamIndex);
            call_game(kTeamResetMarkers, team);
            for (uint32_t entry = team + kTeamPlayers;;) {
                const uint32_t player = load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(entry));
                entry += 4;
                call_game(kPoseRecordInit, player);
                call_game(kPlayerResetFull, load<uint32_t>(player + kPlayerTeamRecord),
                          static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide))));
                call_game(kStartStateClip, player);
                call_game(kEventMode1Setup, load<uint32_t>(player + kPlayerTeamRecord));
                if (entry >= team + kTeamPlayersEnd) break;
                loop_back_edge(0x0C0C8576);
            }
            if (++teamIndex >= kTeamCount) break;
            loop_back_edge(0x0C0C8564);
        }

        uint32_t position = kSavedPositions, angle = kSavedAngles;
        for (uint32_t index = 0;;) {
            const uint32_t player = load<uint32_t>(ctx + kContextPlayers + 4 * index);
            store<uint32_t>(player + kPlayerX, load<uint32_t>(position));
            store<uint32_t>(player + kPlayerZ, load<uint32_t>(position + 4));
            position += 8;
            store<uint32_t>(player + kPlayerAngle, load<uint16_t>(angle));
            angle += 2;
            if (++index >= kPlayerCount) break;
            loop_back_edge(0x0C0C85B6);
        }
    }
    tail_call_game(kBeginEventTrack, load<uint32_t>(ctx + kContextWorld), load<float>(kSavedBallX), kTrackHeight,
                   load<float>(kSavedBallZ));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C8550, match_player_reset_and_event_setup, game::match::reset_players_for_restart)
