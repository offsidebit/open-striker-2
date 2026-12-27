// The competition records: the session (league), the packed session kept in saves, the knockout bracket, the group
// stage, the qualified teams and the competition record. Each is a fixed block of game memory.
//
// The structures lie over the game's own memory, so code that uses them and code that works with addresses see the
// same data. A field whose meaning has not been established is named after its offset. Several header bytes are used
// differently by different screens. Places that index past a table keep working with addresses.
#pragma once
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "competition/functions.h"
#include "guest.h"

namespace vs2::game::competition {

// The game reaches the session, knockout, group and competition records through these pointers, set up once.
inline constexpr uint32_t kSessionPointer = 0x0C2DA628;
inline constexpr uint32_t kKnockoutPointer = 0x0C2DB094;
inline constexpr uint32_t kGroupPointer = 0x0C2DB3D8;
inline constexpr uint32_t kCompetitionPointer = 0x0C2E4B74;
inline constexpr uint32_t kPackedSessionAddress = 0x0C2DA62C;
inline constexpr uint32_t kQualifiedAddress = 0x0C2DB3DC;

struct Pairing {
    int8_t first, second;
};

struct __attribute__((may_alias)) Session {
    static constexpr bool kInGameMemory = true;   // abi.h: passed by reference, never copied

    int8_t screenStep;                  // +0
    int8_t teamCount;                   // +1
    int8_t humanCount;                  // +2    above 1, both pads are read
    int8_t choosingEntrant;             // +3
    uint8_t byte4;                      // +4    cursor row or group, by screen
    int8_t byte5;                       // +5    setup row, grid item or first column, by screen
    int8_t byte6;                       // +6    scroll
    int8_t byte7;                       // +7    choice
    int8_t shownTeam;                   // +8    -2 none
    uint8_t unknown9;
    int16_t pairingIndex;               // +10   on the title screen, a countdown
    int8_t sidesSwapped;                // +12
    int8_t fadeFrame;                   // +13
    uint8_t byte14;                     // +14
    int8_t groupCount;                  // +15
    int8_t enabledTeams;                // +16
    MatchResult headToHead[39][39];     // +17
    Pairing pairings[741];              // +4580
    uint8_t unused6062[2];
    TeamCell entrants[39];              // +6064
    int8_t shuffled[40];                // +6142
    int8_t ranking[40];                 // +6182
    uint8_t cleared6222[16];            // +6222
    uint8_t taken[40];                  // +6238
    uint8_t playerBytes[39][10];        // +6278
};
static_assert(sizeof(MatchResult) == 3 && sizeof(Pairing) == 2 && sizeof(TeamCell) == 2);
static_assert(offsetof(Session, shownTeam) == 8 && offsetof(Session, pairingIndex) == 10 &&
              offsetof(Session, enabledTeams) == 16 && offsetof(Session, headToHead) == 17);
static_assert(offsetof(Session, pairings) == 4580 && offsetof(Session, entrants) == 6064 &&
              offsetof(Session, shuffled) == 6142 && offsetof(Session, ranking) == 6182);
static_assert(offsetof(Session, taken) == 6238 && offsetof(Session, playerBytes) == 6278 && sizeof(Session) == 6668);

struct __attribute__((may_alias)) PackedSession {
    static constexpr bool kInGameMemory = true;

    uint8_t byte0;                      // +0    title row toggle; 1 when the slot screen is done
    uint8_t unknown1;
    uint8_t slotBytes[5];               // +2    used by the slot screen
    uint8_t unknown7[2];
    uint8_t teamCount;                  // +9
    uint16_t pairingCount;              // +10
    TeamCell teams[39];                 // +12
    uint8_t pairingResults[741][3];     // +90
    uint8_t unused2313[3];
    uint8_t playerFlags[98];            // +2316 two bits per player
    uint8_t unused2414[2];
    uint32_t settingsWord;              // +2416
};
static_assert(offsetof(PackedSession, teamCount) == 9 && offsetof(PackedSession, pairingCount) == 10 &&
              offsetof(PackedSession, teams) == 12 && offsetof(PackedSession, pairingResults) == 90);
static_assert(offsetof(PackedSession, playerFlags) == 2316 && offsetof(PackedSession, settingsWord) == 2416 &&
              sizeof(PackedSession) == 2420);

struct __attribute__((may_alias)) Knockout {
    static constexpr bool kInGameMemory = true;

    int8_t matchPlayed;                 // +0    index in the round
    int8_t matchShown;                  // +1
    uint8_t unknown2;
    int8_t roundPlayed;                 // +3    0..4; above 4 the bracket is over
    int8_t roundShown;                  // +4
    int8_t sidesSwapped;                // +5
    int8_t byte6;                       // +6    mode passed on when the sides are set up
    uint8_t screenStep;                 // +7
    int16_t frame;                      // +8
    int16_t markerAngle;                // +10
    TeamCell firstRound[16];            // +12   two cells per match
    TeamCell quarterFinals[8];          // +44
    TeamCell semiFinals[4];             // +60
    TeamCell final[2];                  // +68
    TeamCell champion;                  // +72
    TeamCell thirdPlaceMatch[2];        // +74
    TeamCell thirdPlace;                // +78
    int8_t playerBytes[16][10];         // +80
};
static_assert(offsetof(Knockout, roundPlayed) == 3 && offsetof(Knockout, screenStep) == 7 &&
              offsetof(Knockout, frame) == 8 && offsetof(Knockout, firstRound) == 12);
static_assert(offsetof(Knockout, quarterFinals) == 44 && offsetof(Knockout, semiFinals) == 60 &&
              offsetof(Knockout, final) == 68 && offsetof(Knockout, champion) == 72);
static_assert(offsetof(Knockout, thirdPlace) == 78 && offsetof(Knockout, playerBytes) == 80 && sizeof(Knockout) == 240);

struct GroupStanding {
    int8_t wins, losses, draws;
    uint8_t unknown3;
    int16_t scored, conceded;
};

struct __attribute__((may_alias)) Group {
    static constexpr bool kInGameMemory = true;

    int8_t group;                       // +0
    int8_t matchday;                    // +1
    int8_t matchCursor;                 // +2
    int8_t groupShown;                  // +3
    int8_t sidesSwapped;                // +4
    int8_t byte5;                       // +5    set when the menu is left, passed on to the set-up of sides
    int8_t pageSlide;                   // +6    the menu's page, counting back to 0
    int8_t panelSlide;                  // +7    the menu's lower panel, 0..15
    uint8_t byte8;
    uint8_t unknown9;
    int16_t frame;                      // +10
    int8_t byte12;                      // +12   music choice; panel stage
    int8_t closeRequest;                // +13
    uint8_t byte14;                     // +14   resume flag, row phase or computer-pair flag, by screen
    TeamCell cells[32];                 // +15   four per group
    TeamCell qualified[16];             // +79
    MatchResult results[8][6];          // +111
    uint8_t unused255;
    GroupStanding standings[32];        // +256
    int8_t playerBytes[32][10];         // +512
};
static_assert(sizeof(GroupStanding) == 8);
static_assert(offsetof(Group, pageSlide) == 6 && offsetof(Group, frame) == 10 && offsetof(Group, byte14) == 14 &&
              offsetof(Group, cells) == 15 && offsetof(Group, qualified) == 79);
static_assert(offsetof(Group, results) == 111 && offsetof(Group, standings) == 256 &&
              offsetof(Group, playerBytes) == 512 && sizeof(Group) == 832);

struct __attribute__((may_alias)) Qualified {
    static constexpr bool kInGameMemory = true;

    uint8_t unknown0;
    TeamCell cells[16];                 // +1
    int8_t playerBytes[16][10];         // +33
    uint8_t unknown193;
    uint16_t settingsBits;              // +194
};
static_assert(offsetof(Qualified, cells) == 1 && offsetof(Qualified, playerBytes) == 33 &&
              offsetof(Qualified, settingsBits) == 194 && sizeof(Qualified) == 196);

struct __attribute__((may_alias)) Competition {
    static constexpr bool kInGameMemory = true;

    int32_t ownPair;                    // +0    -2 none
    int32_t ownPlace;                   // +4    -2 none
    uint32_t teamCodeReached[38];       // +8
    uint8_t byte160;                    // +160  meter selection; completed round
    uint8_t setupPending;               // +161
    uint8_t unknown162[2];
    uint32_t holdFlag;                  // +164
    int8_t entryCodes[16];              // +168  by seat
    int8_t quarterPairs[8];             // +184
    int8_t semiPairs[4];                // +192
    int8_t finalPair[2];                // +196
    int8_t quarterWinners[8];           // +198
    int8_t semiWinners[4];              // +206
    int8_t finalWinners[2];             // +210
    int8_t champion;                    // +212
    uint8_t unused213[3];
};
static_assert(offsetof(Competition, teamCodeReached) == 8 && offsetof(Competition, byte160) == 160 &&
              offsetof(Competition, holdFlag) == 164 && offsetof(Competition, entryCodes) == 168);
static_assert(offsetof(Competition, quarterPairs) == 184 && offsetof(Competition, quarterWinners) == 198 &&
              offsetof(Competition, champion) == 212 && sizeof(Competition) == 216);

inline Session& session() { return in_game_memory<Session>(load<uint32_t>(kSessionPointer)); }
inline PackedSession& packed_session() { return in_game_memory<PackedSession>(kPackedSessionAddress); }
inline Knockout& knockout() { return in_game_memory<Knockout>(load<uint32_t>(kKnockoutPointer)); }
inline Group& group() { return in_game_memory<Group>(load<uint32_t>(kGroupPointer)); }
inline Qualified& qualified() { return in_game_memory<Qualified>(kQualifiedAddress); }
inline Competition& competition_record() { return in_game_memory<Competition>(load<uint32_t>(kCompetitionPointer)); }

}  // namespace vs2::game::competition
