// The saved settings record: 2280 bytes of game memory at 0C2DB4B4, ending where the save data block starts.
// It holds the settings, the statistics and the team rankings; from +56 to the end is the save image (magic, CRC).
//
// The structure lies over the game's own memory, so code that uses it and code that works with addresses see the same
// data. A field whose meaning has not been established is named after its offset.
#pragma once
#include <cstddef>
#include <cstdint>

#include "abi.h"

namespace vs2::game::save {

inline constexpr uint32_t kSettingsAddress = 0x0C2DB4B4;

struct ModeSettings {
    uint8_t flags;      // +0  option bits
    int8_t settingB;    // +1  match_phase_stat_code
    int8_t settingC;    // +2  match_mode_setting_column2
    int8_t settingA;    // +3  match_mode_setting_column3
};

struct TeamResult {
    uint16_t games, wins, draws, bestStreak;
};

struct RankEntry {
    int8_t name[4];    // +0  three characters; a zero ends it early
    uint8_t score;     // +4  stat_rows.cpp reads +4 and +5 as signed
    uint8_t net;       // +5
    uint8_t team;      // +6
    uint8_t label;     // +7
    int8_t bar;        // +8  written as flags
    uint8_t unused9[3];
};

struct __attribute__((may_alias)) SettingsRecord {
    static constexpr bool kInGameMemory = true;// abi.h: passed by reference, never copied

    uint8_t language;               // +0
    uint8_t unknown1;               // +1
    uint8_t assignments[2][8];      // +2    per port; read as int8_t
    uint8_t clockMode;              // +18
    uint8_t level;                  // +19
    uint8_t mode6SettingA;          // +20   read as int8_t
    ModeSettings modeSettings[6];   // +21   by match mode % 6
    int8_t musicVolume;             // +45
    int8_t effectVolume;            // +46
    int8_t voiceVolume;             // +47
    uint32_t unlockFlags;           // +48
    uint16_t unlockPoints;          // +52
    uint8_t unused54[2];
    uint32_t imageMagic;            // +56   the save image starts here (2224 bytes)
    uint16_t imageCrc;              // +60
    uint8_t unused62[2];
    uint8_t unknown64[4];           // +64   the CRC covers from here to the end
    uint32_t sealSeed;              // +68
    uint32_t total72;               // +72
    uint32_t total76;               // +76
    uint32_t playTimeTotal;         // +80
    uint8_t unknown84[4];
    uint32_t playTimeMax;           // +88
    uint32_t playTimeMin;           // +92
    uint32_t commitsNormal;         // +96
    uint32_t commitsOther;          // +100
    uint32_t count104;              // +104
    uint32_t commitsAll;            // +108
    uint32_t commitBalance;         // +112
    uint16_t playTimeBuckets[15];   // +116
    uint8_t unused146[2];
    uint32_t totalGames;            // +148
    uint16_t bestStreak;            // +152
    uint16_t streakBuckets[16];     // +154
    uint16_t kindCounts[5];         // +186
    uint32_t sessions;              // +196
    uint16_t sessionsByTeam[38];    // +200
    uint8_t unused276[2];
    TeamResult teamTotals[38];      // +278
    uint8_t ranking[37];            // +582
    uint8_t unused619;
    TeamResult resultHistory[4][37]; // +620  row 0 newest
    TeamResult todayResults[38];    // +1804
    uint8_t previousRanking[37];    // +2108
    uint8_t unused2145[3];
    uint32_t rankingDate;           // +2148
    RankEntry bestTeams[10];        // +2152
    uint32_t team37Games[2];        // +2272
};
static_assert(sizeof(ModeSettings) == 4 && sizeof(TeamResult) == 8 && sizeof(RankEntry) == 12);
static_assert(offsetof(SettingsRecord, language) == 0 &&
              offsetof(SettingsRecord, unknown1) == 1 &&
              offsetof(SettingsRecord, assignments) == 2 &&
              offsetof(SettingsRecord, clockMode) == 18);
static_assert(offsetof(SettingsRecord, level) == 19 &&
              offsetof(SettingsRecord, mode6SettingA) == 20 &&
              offsetof(SettingsRecord, modeSettings) == 21 &&
              offsetof(SettingsRecord, musicVolume) == 45);
static_assert(offsetof(SettingsRecord, effectVolume) == 46 &&
              offsetof(SettingsRecord, voiceVolume) == 47 &&
              offsetof(SettingsRecord, unlockFlags) == 48 &&
              offsetof(SettingsRecord, unlockPoints) == 52);
static_assert(offsetof(SettingsRecord, unused54) == 54 &&
              offsetof(SettingsRecord, imageMagic) == 56 &&
              offsetof(SettingsRecord, imageCrc) == 60 &&
              offsetof(SettingsRecord, unused62) == 62);
static_assert(offsetof(SettingsRecord, unknown64) == 64 &&
              offsetof(SettingsRecord, sealSeed) == 68 &&
              offsetof(SettingsRecord, total72) == 72 &&
              offsetof(SettingsRecord, total76) == 76);
static_assert(offsetof(SettingsRecord, playTimeTotal) == 80 &&
              offsetof(SettingsRecord, unknown84) == 84 &&
              offsetof(SettingsRecord, playTimeMax) == 88 &&
              offsetof(SettingsRecord, playTimeMin) == 92);
static_assert(offsetof(SettingsRecord, commitsNormal) == 96 &&
              offsetof(SettingsRecord, commitsOther) == 100 &&
              offsetof(SettingsRecord, count104) == 104 &&
              offsetof(SettingsRecord, commitsAll) == 108);
static_assert(offsetof(SettingsRecord, commitBalance) == 112 &&
              offsetof(SettingsRecord, playTimeBuckets) == 116 &&
              offsetof(SettingsRecord, unused146) == 146 &&
              offsetof(SettingsRecord, totalGames) == 148);
static_assert(offsetof(SettingsRecord, bestStreak) == 152 &&
              offsetof(SettingsRecord, streakBuckets) == 154 &&
              offsetof(SettingsRecord, kindCounts) == 186 &&
              offsetof(SettingsRecord, sessions) == 196);
static_assert(offsetof(SettingsRecord, sessionsByTeam) == 200 &&
              offsetof(SettingsRecord, unused276) == 276 &&
              offsetof(SettingsRecord, teamTotals) == 278 &&
              offsetof(SettingsRecord, ranking) == 582);
static_assert(offsetof(SettingsRecord, unused619) == 619 &&
              offsetof(SettingsRecord, resultHistory) == 620 &&
              offsetof(SettingsRecord, todayResults) == 1804 &&
              offsetof(SettingsRecord, previousRanking) == 2108);
static_assert(offsetof(SettingsRecord, unused2145) == 2145 &&
              offsetof(SettingsRecord, rankingDate) == 2148 &&
              offsetof(SettingsRecord, bestTeams) == 2152 &&
              offsetof(SettingsRecord, team37Games) == 2272);
static_assert(sizeof(SettingsRecord) == 2280);

inline SettingsRecord& settings() { return in_game_memory<SettingsRecord>(kSettingsAddress); }

}  // namespace vs2::game::save
