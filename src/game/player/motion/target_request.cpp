// Target position requests derived from the player's team record.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Forwards the team record's stored target (+512/+516) to player_set_target_pos together with a movement mode and a
// word. The mode is 2 when the player's object is one of eight special objects, otherwise it follows the team flags
// (+480): 3 when bit 2 is set, 4 when only bit 5 is, else 1. The word comes from the team record (+520) when its
// flag bit 1 is set and from the player (+44) otherwise. Always answers 7.
int32_t player_request_team_target(uint32_t player, ContextPointer context) {
    constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // (team record, mode, word, x, z)
    constexpr uint32_t kCtxObjects = 56;
    constexpr uint32_t kPlayerObject = 68, kPlayerWord = 44, kPlayerTeamRecord = 3328;
    constexpr uint32_t kTeamFlags = 480, kTeamTargetX = 512, kTeamTargetZ = 516, kTeamWord = 520;
    constexpr uint32_t kFlagUseTeamWord = 2, kFlagModeThree = 4, kFlagModeFour = 32;
    constexpr uint32_t kModeSpecial = 2, kModeThree = 3, kModeFour = 4, kModeDefault = 1;
    constexpr uint32_t kFrameBytes = 16;  // three saved registers and the return address
    constexpr int32_t kResult = 7;
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kCtxObjects) +
                                           4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerObject)));
    const uint32_t id = load<uint32_t>(object);
    const bool special = id == 627 || id == 635 || id == 628 || id == 629 || id == 625 || id == 626 || id == 610 ||
                         id == 549;
    uint32_t mode = kModeDefault;
    if (special) {
        mode = kModeSpecial;
    } else if ((load<uint32_t>(team + kTeamFlags) & kFlagModeThree) != 0) {
        mode = kModeThree;
    } else if ((load<uint32_t>(team + kTeamFlags) & kFlagModeFour) != 0) {
        mode = kModeFour;
    }
    const uint32_t word = (load<uint32_t>(team + kTeamFlags) & kFlagUseTeamWord) != 0
                              ? load<uint32_t>(team + kTeamWord)
                              : load<uint32_t>(player + kPlayerWord);
    const float x = load<float>(team + kTeamTargetX), z = load<float>(team + kTeamTargetZ);
    call_game(kSetTargetPos, team, mode, word, x, z);
    return kResult;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DF808, player_request_team_target, game::player::player_request_team_target)
