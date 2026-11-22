// AI veto on starting an action (tentative from the original analysis: player_check_action_allowed). Returns 1 when
// the action is vetoed, 0 when it may go ahead. `player` is the acting player's AI record, `other` the player
// record whose profile (+3328) is compared, `pair` two signed bytes, `mode` a code (only its low byte is used). The
// context object (r14) gives the match record (+8) and the team records (+76). Field meanings are not established
// beyond what the code shows; offsets are written out.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kMatchSideA = 60, kMatchSideB = 76, kMatchSideC = 188, kMatchSideD = 196;  // words
constexpr uint32_t kTeamHeading = 88;         // s16

constexpr uint32_t kOtherSide = 12;           // s8
constexpr uint32_t kOtherTeam = 14;           // s8
constexpr uint32_t kOtherWord44 = 44, kOtherWord48 = 48;
constexpr uint32_t kOtherProfile = 3328;

constexpr uint32_t kPlayerEntry = 4;          // word: action entry (byte +16, byte +24, word +136; word +0)
constexpr uint32_t kPlayerHeading = 52;       // word
constexpr uint32_t kPlayerFacing = 60;        // word
constexpr uint32_t kPlayerByte80 = 80, kPlayerByte81 = 81, kPlayerByte82 = 82;
constexpr uint32_t kPlayerState = 84;         // s8, compared with the profile's +24
constexpr uint32_t kPlayerFlag85 = 85, kPlayerKind86 = 86, kPlayerFlag87 = 87;
constexpr uint32_t kPlayerByte197 = 197;
constexpr uint32_t kPlayerLinked = 208;

constexpr uint32_t kProfileState = 24;        // s8
constexpr uint32_t kProfileWord40 = 40;
constexpr uint32_t kProfileHeading = 52;      // word
constexpr uint32_t kProfileByte64 = 64, kProfileByte65 = 65;  // s8
constexpr uint32_t kProfileByte208 = 208;     // s8
constexpr uint32_t kProfileByte556 = 556;     // s8
constexpr uint32_t kProfileSlot = 964;        // byte

constexpr uint32_t kEntryByte16 = 16, kEntryKind = 24, kEntryWord136 = 136;

int32_t heading_gap(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

uint8_t entry_kind(uint32_t player) { return load<uint8_t>(load<uint32_t>(player + kPlayerEntry) + kEntryKind); }

enum class Step { Veto, Allow, CheckEntry, CheckProfile };

// The part that runs while the player is linked (+208 == 1).
Step linked_checks(uint32_t player, uint32_t other, uint32_t profile, uint32_t pair, uint8_t mode, uint32_t ctx) {
    if (load<uint8_t>(player + kPlayerFlag85) == 0) {
        if (load<uint8_t>(player + kPlayerKind86) == 7 && load<int32_t>(load<uint32_t>(player + kPlayerEntry)) == 6) {
            return Step::Allow;
        }
        const uint32_t match = load<uint32_t>(ctx + kContextMatch);
        const int32_t side = load<int8_t>(other + kOtherSide);
        if (load<int32_t>(match + kMatchSideC) == side) return Step::Allow;
        if (load<int32_t>(match + kMatchSideD) == side) return Step::Allow;

        const bool samePair = load<int8_t>(player + kPlayerByte80) == load<int8_t>(pair) &&
                              load<int8_t>(player + kPlayerByte82) == load<int8_t>(pair + 1);
        if (!samePair) {
            if (mode == 1 && load<int8_t>(player + kPlayerFlag87) == 1) return Step::Veto;
            if (load<uint8_t>(profile + kProfileSlot) == 1) return Step::Veto;
            const bool profileBusy =
                load<int8_t>(profile + kProfileByte208) != 0 && load<int8_t>(profile + kProfileByte556) != 0;
            if (!profileBusy && entry_kind(player) != 1) return Step::Veto;
        }
        if (mode != 4) return Step::CheckEntry;
        return entry_kind(player) == 1 ? Step::CheckEntry : Step::Veto;
    }

    if (mode == 1) {
        const uint8_t kind = load<uint8_t>(player + kPlayerKind86);
        if (kind == 5) return Step::Allow;
        if (kind == 11) return Step::Allow;
        const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * load<int8_t>(other + kOtherTeam));
        if (heading_gap(load<int16_t>(team + kTeamHeading), load<uint32_t>(player + kPlayerHeading)) > 4095) {
            return Step::Veto;
        }
        if (heading_gap(load<uint32_t>(profile + kProfileHeading), load<uint32_t>(player + kPlayerFacing)) > 8191) {
            return Step::Veto;
        }
        if (load<uint32_t>(load<uint32_t>(player + kPlayerEntry) + kEntryWord136) == 0) return Step::CheckEntry;
        return load<uint8_t>(player + kPlayerByte81) == load<int8_t>(profile + kProfileByte65) ? Step::CheckEntry
                                                                                                : Step::Veto;
    }
    if (mode == 0) {
        if (entry_kind(player) == 1) return Step::CheckEntry;
        const uint32_t match = load<uint32_t>(ctx + kContextMatch);
        const int32_t side = load<int8_t>(other + kOtherSide);
        if (load<int32_t>(match + kMatchSideA) == side) return Step::CheckEntry;
        if (load<int32_t>(match + kMatchSideB) == side) return Step::CheckEntry;
        if (load<int8_t>(profile + kProfileByte556) != 0) return Step::CheckEntry;
        return load<uint8_t>(player + kPlayerByte80) == load<int8_t>(profile + kProfileByte64) ? Step::CheckEntry
                                                                                                : Step::Veto;
    }
    return Step::CheckEntry;  // mode 7 and every other mode
}

}  // namespace

// ai_action_vetoed @0C0629B4: 1 when the action is vetoed, else 0.
int32_t action_vetoed(uint32_t player, uint32_t other, uint32_t pair, uint32_t modeWord, ContextPointer context) {
    const uint32_t profile = load<uint32_t>(other + kOtherProfile);
    if (load<int8_t>(player + kPlayerState) != load<int8_t>(profile + kProfileState)) return 1;

    Step step = Step::CheckProfile;
    if (load<uint8_t>(player + kPlayerLinked) == 1) {
        step = linked_checks(player, other, profile, pair, static_cast<uint8_t>(modeWord), context.address);
        if (step == Step::Veto) return 1;
        if (step == Step::Allow) return 0;
    }
    if (step == Step::CheckEntry) {
        if (load<uint8_t>(load<uint32_t>(player + kPlayerEntry) + kEntryByte16) == 2 &&
            load<uint32_t>(other + kOtherWord44) != load<uint32_t>(other + kOtherWord48)) {
            const uint8_t slot = load<uint8_t>(profile + kProfileSlot);
            if (slot == 2 || slot == 3 || slot == 4) return 1;
        }
    }
    if (load<int32_t>(profile + kProfileWord40) != 6) return 0;
    if (load<uint8_t>(player + kPlayerByte197) == 1) return 1;
    return load<uint8_t>(player + kPlayerByte197) == 2 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0629B4, ai_action_vetoed, game::player::action_vetoed)
