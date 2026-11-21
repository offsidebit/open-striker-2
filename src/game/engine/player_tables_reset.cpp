// Resetting per-player tables of the current object (a match-level record holding pointers to
// the 22 player records), then rebuilding the formatted texts.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kObjectPlayers = 196;  // object: 22 words, one player record per pitch slot
constexpr int kPlayerCount = 22;
constexpr int kPlayersPerTeam = 11;

// Player record fields reset here (their meaning is not established).
constexpr uint32_t kPlayerMarker = 1244;        // word: 0 while resetting, 99 afterwards
constexpr uint32_t kPlayerTriples = 1248;       // 22 entries of three floats
constexpr uint32_t kPlayerSingles = 1512;       // 22 floats
constexpr int kEntryCount = 22;
constexpr int32_t kMarkerReady = 99;

constexpr uint32_t kFormatTexts = 0x0C0E137E;   // text_format_expand(team) (uses the current object too)

uint32_t player(ContextPointer object, int slot) { return load<uint32_t>(object.address + kObjectPlayers + 4 * slot); }

}  // namespace

// Sets every entry of each player's two float tables to 1.0, formats the texts of both teams,
// and marks every player with 99.
void team_reset_player_tables(ContextPointer object) {
    GuestFrame frame(24);  // five saved registers and pr
    for (int slot = 0; slot < kPlayerCount; ++slot) {
        const uint32_t record = player(object, slot);
        for (int entry = 0; entry < kEntryCount; ++entry) {
            store<int32_t>(record + kPlayerMarker, 0);  // (stored again on every entry)
            for (int k = 0; k < 3; ++k) store<float>(record + kPlayerTriples + 12 * entry + 4 * k, 1.0f);
            store<float>(record + kPlayerSingles + 4 * entry, 1.0f);
        }
    }
    call_game(kFormatTexts, 0);
    call_game(kFormatTexts, 1);
    for (int team = 0; team < 2; ++team) {
        for (int index = 0; index < kPlayersPerTeam; ++index) {
            store<int32_t>(player(object, kPlayersPerTeam * team + index) + kPlayerMarker, kMarkerReady);
        }
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0E137A, team_reset_player_tables, game::engine::team_reset_player_tables)
