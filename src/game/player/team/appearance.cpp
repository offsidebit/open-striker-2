// Per-team appearance ids. Each player record holds four 38-byte parts at +3332 whose halfword at +2 is an id
// (the values, 0x41xx and 0x6Fxx/0x70xx, look like model or texture ids); these functions choose between two id
// sets depending on the kind byte of the player's descriptor. Meanings are partly guessed and named neutrally.
//
// The match context (r14) is a ContextPointer: +12 the current team record (byte +35: team index, 255 = none),
// +56 the descriptor table (one word per descriptor id), +196 one word per player (11 per team).
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextTeam = 12;
constexpr uint32_t kContextDescriptors = 56;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kTeamIndex = 35;  // byte in the team record
constexpr uint8_t kNoTeam = 255;
constexpr uint32_t kPlayersPerTeam = 11;

constexpr uint32_t kPlayerActive = 0x00;        // word: non-zero when the player is in use
constexpr uint32_t kPlayerFlags = 28;           // word: bit 0x2000 = has appearance parts
constexpr uint32_t kHasParts = 0x2000;
constexpr uint32_t kPlayerDescriptor = 68;      // s16: descriptor id
constexpr uint32_t kDescriptorKind = 17;        // byte in the descriptor
constexpr uint32_t kPlayerParts = 3332;         // four 38-byte parts
constexpr uint32_t kPartsBytes = 152;
constexpr uint32_t kPartSize = 38;
constexpr uint32_t kPartId = 2;                 // s16 in a part

constexpr uint32_t kAppearanceMode = 0x0C2855CC;  // word: 1 selects the per-player id tables
constexpr uint32_t kIdsSpecialKinds = 0x0C192E28;  // 11 s16 ids (one per player) for the special kinds; -1 = keep
constexpr uint32_t kIdsOtherKinds = 0x0C192E3E;    // 11 s16 ids for the other kinds; -1 = keep
constexpr uint32_t kKeeperSwaps = 0x0C2E46B0;     // 3 bytes: 0 = plain ids applied, 1 = special ids applied
constexpr uint32_t kSwapIdsSpecial = 0x0C134578;  // 3 s16 ids
constexpr uint32_t kSwapIdsPlain = 0x0C13457E;    // 3 s16 ids
constexpr uint32_t kSwapPlayers[] = {9, 5, 3};    // players (within the team) the three swap entries belong to

constexpr int16_t kKeepId = -1;
constexpr int16_t kSpecialDescriptor = 638;
constexpr uint32_t kPlayerTurn = 1184;  // float: compared with 170 and 180
constexpr uint32_t kPlayerWeights = 1248;  // 22 float triples
constexpr uint32_t kWeightsBytes = 264;
constexpr uint32_t kWeightSize = 12;
constexpr uint32_t kPlayerWeightSum = 1516;  // float

// Descriptor kinds that use the special ids.
bool special_kind(uint32_t kind) { return kind == 55 || kind == 66 || kind == 68 || kind == 34 || kind == 70; }

uint32_t descriptor_kind(uint32_t player, ContextPointer context) {
    const int32_t id = load<int16_t>(player + kPlayerDescriptor);
    const uint32_t descriptor = load<uint32_t>(load<uint32_t>(context.address + kContextDescriptors) + 4 * id);
    return load<uint8_t>(descriptor + kDescriptorKind);
}

// The id is re-read from its table for every part, as the original does.
void set_part_ids(uint32_t player, uint32_t idAddress) {
    const uint32_t end = player + kPlayerParts + kPartsBytes;
    for (uint32_t part = player + kPlayerParts; part < end; part += kPartSize) {
        store<int16_t>(part + kPartId, load<int16_t>(idAddress));
    }
}

uint32_t team_player(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kContextPlayers + 4 * index);
}

void set_weight(uint32_t triple, float value) {
    store<float>(triple + 8, value);
    store<float>(triple + 4, value);
    store<float>(triple + 0, value);
}

}  // namespace

// player_refresh_team_appearance @0C095324: refreshes the appearance ids of the current team. In mode 1 every player with parts gets
// its id from one of two per-player tables (by descriptor kind). Otherwise three particular players flip between
// two ids when their kind and recorded state disagree, and finally the team's first player, when its descriptor is
// 638 and its value at +1184 exceeds 170, gets a weight set (scaled by (180 - value) / 10 below 180, else a reset
// of all 22 weights with the ninth one at 1).
void refresh_team_appearance(ContextPointer context) {
    constexpr float kTurnLow = 170.0f;
    constexpr float kTurnHigh = 180.0f;
    constexpr float kTurnScale = 0x1.999998p-4f;  // game value 0.099999994 (0x3DCCCCCC)
    constexpr uint32_t kHighWeight = 8;  // triple set to 1 by the reset

    const uint8_t teamIndex = load<uint8_t>(load<uint32_t>(context.address + kContextTeam) + kTeamIndex);
    if (teamIndex == kNoTeam) return;
    const uint32_t first = teamIndex * kPlayersPerTeam;

    if (load<uint32_t>(kAppearanceMode) == 1) {
        for (uint32_t i = 0; i < kPlayersPerTeam; ++i) {
            const uint32_t player = team_player(context, first + i);
            if ((load<uint32_t>(player + kPlayerFlags) & kHasParts) == 0) continue;
            if (load<uint32_t>(player + kPlayerActive) == 0) continue;
            if (load<int16_t>(kIdsSpecialKinds + 2 * i) == kKeepId) continue;
            if (load<int16_t>(kIdsOtherKinds + 2 * i) == kKeepId) continue;
            const uint32_t ids = special_kind(descriptor_kind(player, context)) ? kIdsSpecialKinds : kIdsOtherKinds;
            set_part_ids(player, ids + 2 * i);
        }
        return;
    }

    uint32_t player = team_player(context, first + kSwapPlayers[0]);
    for (uint32_t k = 0; k < 3; ++k) {
        if ((load<uint32_t>(player + kPlayerFlags) & kHasParts) != 0 && load<uint32_t>(player + kPlayerActive) != 0) {
            const uint32_t kind = descriptor_kind(player, context);
            const uint8_t applied = load<uint8_t>(kKeeperSwaps + k);
            if (applied == 0) {
                if (special_kind(kind)) {
                    set_part_ids(player, kSwapIdsSpecial + 2 * k);
                    store<uint8_t>(kKeeperSwaps + k, static_cast<uint8_t>(load<uint8_t>(kKeeperSwaps + k) + 1));
                }
            } else if (applied == 1) {
                if (!special_kind(kind)) {
                    set_part_ids(player, kSwapIdsPlain + 2 * k);
                    store<uint8_t>(kKeeperSwaps + k, static_cast<uint8_t>(load<uint8_t>(kKeeperSwaps + k) - 1));
                }
            }
        }
        if (k == 0)
            player = team_player(context, first + kSwapPlayers[1]);
        else if (k == 1)
            player = team_player(context, first + kSwapPlayers[2]);
    }

    const uint32_t leader = team_player(context, first);
    if (load<int16_t>(leader + kPlayerDescriptor) != kSpecialDescriptor) return;
    const float turn = load<float>(leader + kPlayerTurn);
    if (!(turn > kTurnLow)) return;
    if (kTurnHigh > turn) {
        const float weight = (kTurnHigh - turn) * kTurnScale;
        set_weight(leader + kPlayerWeights + kWeightSize, weight);
        store<float>(leader + kPlayerWeightSum, weight);
        return;
    }
    const uint32_t end = leader + kPlayerWeights + kWeightsBytes;
    for (uint32_t triple = leader + kPlayerWeights; triple < end; triple += kWeightSize) set_weight(triple, 0.0f);
    store<float>(leader + kPlayerWeightSum, 0.0f);
    set_weight(leader + kPlayerWeights + kHighWeight * kWeightSize, 1.0f);
    store<float>(leader + kPlayerWeightSum, 1.0f);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C095324, player_refresh_team_appearance, game::player::refresh_team_appearance)
