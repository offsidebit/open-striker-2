// Per-frame decision whether a player (re)starts its paired state with another player through ai_reset_on_state_entry
// (tentative from the original analysis: player_update_state, "updates player state flags against team and ball
// ownership"). The decision reads the context object (r14): the world record at +4 and the match record at +8.
// Field meanings are not established beyond what the code shows; offsets are written out.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kWorldHolder = 14496;      // word, compared with the player's +108 / +72
constexpr uint32_t kWorldOwner = 14504;       // word: owning side
constexpr uint32_t kWorldEntry = 15496;       // word: pointer to a record whose byte +16 is a kind
constexpr uint32_t kMatchSide = 192;          // word: a side

constexpr uint32_t kOtherProfile = 3328;
constexpr uint32_t kOtherSide = 12;           // s8

constexpr uint32_t kPlayerLink = 4;           // word: linked descriptor
constexpr uint32_t kPlayerWord52 = 52;
constexpr uint32_t kPlayerHolderB = 72;       // word
constexpr uint32_t kPlayerByte81 = 81;
constexpr uint32_t kPlayerByte84 = 84;
constexpr uint32_t kPlayerByte86 = 86;
constexpr uint32_t kPlayerHolderA = 108;      // word
constexpr uint32_t kPlayerPaired = 112;       // s8
constexpr uint32_t kPlayerActive = 113;       // s8
constexpr uint32_t kPlayerRestart = 115;      // byte: set to 1 before a restart
constexpr uint32_t kPlayerByte119 = 119;
constexpr uint32_t kPlayerAction = 137;
constexpr uint32_t kPlayerLinked = 208;

constexpr uint32_t kDescriptorKind = 24;      // byte in a descriptor
constexpr uint32_t kDescriptorRole = 19;      // s8 in a descriptor
constexpr uint32_t kRecordKind = 16;          // byte

constexpr uint32_t kProfileMode = 24;         // byte
constexpr uint32_t kProfileByte65 = 65;       // s8
constexpr uint32_t kProfileWord76 = 76;
constexpr uint32_t kProfileByte122 = 122;     // s8
constexpr uint32_t kProfileRank = 208;        // byte
constexpr uint32_t kProfileHolder = 552;      // word
constexpr uint32_t kProfileSlotB = 964;       // s8
constexpr uint32_t kProfileSlotA = 965;       // s8

constexpr uint32_t kTakeMatchingEntry = 0x0C070798;  // ai_take_matching_entry(player, other)
constexpr uint32_t kPhaseCheck = 0x0C0630A0;         // ai_heading_between_posts(player, other, word)
constexpr uint32_t kStartPairState = 0x0C070378;  // ai_reset_on_state_entry(player, other, restart)

enum class Outcome { None, Start, Restart };

bool slot_in_2_to_4(uint8_t value) { return value == 2 || value == 3 || value == 4; }

// Kind-2 descriptors: the player starts when the profile's holder is this player's and the rank is below 2.
Outcome kind_two_outcome(uint32_t player, uint32_t profile, Outcome onMatch) {
    if (load<uint32_t>(profile + kProfileHolder) != load<uint32_t>(player + kPlayerHolderA)) return onMatch;
    if (load<uint8_t>(profile + kProfileRank) >= 2) return Outcome::None;
    return onMatch;
}

Outcome decide(uint32_t player, uint32_t other, uint32_t ctx) {
    GuestFrame frame(28);  // five saved registers, the return address and one local word
    const uint32_t profile = load<uint32_t>(other + kOtherProfile);

    if (load<int8_t>(player + kPlayerActive) == 1) {
        const uint32_t descriptor = load<uint32_t>(player);
        bool restart = false;
        if (load<uint8_t>(descriptor + kDescriptorKind) == 1) {
            bool checkMatch = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldHolder) ==
                              load<uint32_t>(player + kPlayerHolderA);
            if (!checkMatch) {
                if (load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwner) ==
                        load<int8_t>(other + kOtherSide) ||
                    load<uint8_t>(player + kPlayerByte119) != 3) {
                    restart = true;
                } else {
                    const uint32_t entry = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldEntry);
                    if (load<uint8_t>(entry + kRecordKind) != 4)
                        restart = true;
                    else
                        checkMatch = true;
                }
            }
            if (checkMatch &&
                load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide) == load<int8_t>(other + kOtherSide)) {
                restart = true;
            }
        }
        if (!restart) {
            if (load<uint8_t>(descriptor + kDescriptorKind) != 2) return Outcome::None;
            if (kind_two_outcome(player, profile, Outcome::Restart) == Outcome::None) return Outcome::None;
        }
        store<int8_t>(player + kPlayerRestart, 1);
        return Outcome::Restart;
    }

    if (load<uint8_t>(player + kPlayerLinked) != 1) return Outcome::None;
    if (call_game<int32_t>(kTakeMatchingEntry, player, other) == 1) return Outcome::None;

    if (load<int8_t>(player + kPlayerPaired) == 1) {
        const uint8_t kind = load<uint8_t>(load<uint32_t>(player + kPlayerLink) + kDescriptorKind);
        if (kind != 1) {
            if (kind != 2) return Outcome::None;
            return kind_two_outcome(player, profile, Outcome::Start);
        }
        const uint32_t world = load<uint32_t>(ctx + kContextWorld);
        const uint32_t link = load<uint32_t>(player + kPlayerLink);
        const uint32_t linkCode = load<uint32_t>(link);
        if (load<uint32_t>(world + kWorldHolder) != load<uint32_t>(player + kPlayerHolderA)) return Outcome::Start;
        if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide) == load<int8_t>(other + kOtherSide)) {
            return Outcome::Start;
        }
        const bool ownedByOther = load<uint8_t>(link + kRecordKind) != 4 &&
                                  load<int32_t>(world + kWorldOwner) == load<int8_t>(other + kOtherSide);
        if (!ownedByOther && load<uint8_t>(player + kPlayerByte86) == 1 &&
            load<uint8_t>(player + kPlayerByte81) != load<int8_t>(profile + kProfileByte65) &&
            load<int32_t>(profile + kProfileWord76) > 4) {
            return Outcome::Start;
        }
        if (load<uint8_t>(player + kPlayerAction) == 2 && load<uint8_t>(link + kRecordKind) == 5 &&
            load<int8_t>(profile + kProfileByte122) == 1) {
            return Outcome::Start;
        }
        if (load<uint8_t>(profile + kProfileMode) != 3) return Outcome::None;
        // Codes 345..348 and 44..58 (low 16 bits of the link's first word) need the phase check.
        const uint32_t code = linkCode & 0xFFFF;
        const bool inHighBand = code >= 345 && !(code > 348);
        if (!inHighBand) {
            if (!(code >= 44)) return Outcome::None;
            if (code > 58) return Outcome::None;
        }
        if (call_game<int32_t>(kPhaseCheck, player, other, load<uint32_t>(player + kPlayerWord52)) == 1) {
            return Outcome::Start;
        }
        return Outcome::None;
    }

    if (load<uint8_t>(load<uint32_t>(player + kPlayerLink) + kDescriptorKind) == 2 &&
        load<uint8_t>(profile + kProfileRank) >= 2) {
        return Outcome::Restart;
    }
    if (load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldHolder) == load<uint32_t>(player + kPlayerHolderB)) {
        if (load<int8_t>(player + kPlayerActive) != 0) return Outcome::None;
        const uint8_t slotA = static_cast<uint8_t>(load<int8_t>(profile + kProfileSlotA));
        const uint8_t slotB = static_cast<uint8_t>(load<int8_t>(profile + kProfileSlotB));
        if (slot_in_2_to_4(slotA)) return Outcome::None;
        return slot_in_2_to_4(slotB) ? Outcome::Restart : Outcome::None;
    }
    const uint8_t byte84 = static_cast<uint8_t>(load<int8_t>(player + kPlayerByte84));
    if (load<int8_t>(load<uint32_t>(player + kPlayerLink) + kDescriptorRole) != 0) return Outcome::None;
    return (byte84 == 1 || byte84 == 2 || byte84 == 3 || byte84 == 4) ? Outcome::Start : Outcome::None;
}

}  // namespace

// ai_refresh_pair_state @0C0698B0: starts (restart flag 0) or restarts (flag 1) the paired state of `player` with `other`
// when the conditions above hold; the call is the original's tail jump.
void refresh_pair_state(uint32_t player, uint32_t other, ContextPointer context) {
    switch (decide(player, other, context.address)) {
        case Outcome::None: return;
        case Outcome::Start: tail_call_game<void>(kStartPairState, player, other, 0); return;
        case Outcome::Restart: tail_call_game<void>(kStartPairState, player, other, 1); return;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0698B0, ai_refresh_pair_state, game::player::refresh_pair_state)
