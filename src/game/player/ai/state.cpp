// Helpers of the player AI that read the team record (pointer at +0xD00 of the match record) and per-player tables.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = 0xD00;  // in the match record: pointer to the team record

// ---- sync_state_flag_0xc5 -------------------------------------------------------------------------------------
constexpr uint32_t kTeamStateCode = 0x18;      // byte in the team record
constexpr uint32_t kStateFlagOut = 0xC5;       // byte in the player that receives the result
// Offset (inside the player's descriptor) of the capability byte that belongs to each team state code 0..8.
// Codes without an entry (5, 6 and anything above 8) use the entry of code 0.
constexpr uint32_t kCapabilityOffsets[] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA0, 0xA0, 0xA5, 0xA6};

// ---- pair_fixups ----------------------------------------------------------------------------------------------
constexpr uint32_t kVectorX = 0x1C;            // float in a player record
constexpr uint32_t kTypeCode = 0x11;           // byte: kind of player
constexpr int32_t kSpecialIdAlone = 0x1FA;     // first player with this id: output fixed to 0.05
constexpr int32_t kLeadIds[] = {0x16C, 0x16D, 0x16E, 0x16F, 0x170};
constexpr int32_t kTrailIds[] = {0x171, 0x172, 0x173, 0x174, 0x175, 0x176, 0x177, 0x178, 0x179};
constexpr uint8_t kLeadPartnerType = 23;       // partner kind that damps the first output
constexpr uint8_t kTrailPartnerType = 14;      // partner kind that damps the second output
constexpr float kAloneValue = 0.04999999701976776f;
constexpr float kLeadDamping = 0.29999998211860657f;
constexpr float kTrailDamping = 0.699999988079071f;

// ---- motion flag ----------------------------------------------------------------------------------------------
constexpr uint32_t kMotionValue = 0x478;       // float in the player
constexpr float kMotionThreshold = 0x1.233332p+3f;  // 9.1
constexpr uint32_t kTeamModeFlagsOffset = 0xB4;
constexpr uint32_t kTeamModeMask = 0x18;

// ---- angle step -----------------------------------------------------------------------------------------------
constexpr uint32_t kTeamAngleSource = 0xF4;    // signed word in the team record
constexpr uint32_t kPlayerAngle = 0x10;        // word in the player
constexpr int32_t kAngleSnap = 0x1000;
constexpr int32_t kAngleSnapMask = -0x2000;    // keeps the top three bits of the 16-bit angle
constexpr int32_t kMaxAngleStep = 0x3FFF;

// ---- pair metric ----------------------------------------------------------------------------------------------
constexpr uint32_t kPairTable = 0x0C1929E0;    // 8-byte entries: {first, second} player slot indices
constexpr uint32_t kSlotMaskTable = 0x0C1939F8;  // one mask word per slot index
constexpr uint32_t kPlayerMask = 0x20;         // word in the player, tested against the mask
constexpr uint32_t kSlotArray = 0x780;         // 64-byte slot records in the player
constexpr uint32_t kSlotStride = 0x40;
constexpr uint32_t kSlotMetric = 0x34;         // float in a slot record
constexpr float kHalf = 0.5f;

bool is_one_of(int32_t value, const int32_t* begin, const int32_t* end) {
    for (const int32_t* it = begin; it != end; ++it) {
        if (*it == value) return true;
    }
    return false;
}

template <size_t N>
bool is_one_of(int32_t value, const int32_t (&list)[N]) {
    return is_one_of(value, list, list + N);
}

}  // namespace

// Copies (or clears) the player's flag at +0xC5 from the team state code, depending on whether the player's
// descriptor has the capability byte belonging to that code.
void sync_state_flag_0xc5(uint32_t player, uint32_t match) {
    const uint32_t team = load<uint32_t>(match + kTeamPointer);
    const uint8_t code = load<uint8_t>(team + kTeamStateCode);
    const uint32_t offset = code < sizeof kCapabilityOffsets / sizeof *kCapabilityOffsets ? kCapabilityOffsets[code]
                                                                                       : kCapabilityOffsets[0];
    const uint32_t descriptor = load<uint32_t>(player);
    if (load<uint8_t>(descriptor + offset) == 0) {
        store<uint8_t>(player + kStateFlagOut, 0);
    } else {
        store<uint8_t>(player + kStateFlagOut, load<uint8_t>(team + kTeamStateCode));
    }
}

// Reads the x of two players into out parameters, with fixed-up values for some player kinds: the first output is 0.05
// for one special id, and is damped by 0.3 for the "lead" ids when the other player is of kind 23; the second output
// is damped by 0.7 for the "trail" ids when the first player is of kind 14.
void pair_positions(uint32_t first, uint32_t second, uint32_t outFirst, uint32_t outSecond) {
    store<float>(outFirst, load<float>(first + kVectorX));
    store<float>(outSecond, load<float>(second + kVectorX));
    const int32_t firstId = load<int32_t>(first);
    if (firstId == kSpecialIdAlone) {
        store<float>(outFirst, kAloneValue);
    } else if (is_one_of(firstId, kLeadIds)) {
        if (load<uint8_t>(second + kTypeCode) == kLeadPartnerType) {
            store<float>(outFirst, load<float>(outFirst) * kLeadDamping);
        }
    }
    const int32_t secondId = load<int32_t>(second);
    if (is_one_of(secondId, kTrailIds)) {
        if (load<uint8_t>(first + kTypeCode) == kTrailPartnerType) {
            store<float>(outSecond, load<float>(outSecond) * kTrailDamping);
        }
    }
}

// True when the value at +0x478 has magnitude above 9.1 and the flags word of the record at +0xD00 (the team record)
// has a bit of mask 0x18 set.
bool motion_flag(uint32_t player) {
    const float magnitude = std::fabs(load<float>(player + kMotionValue));
    if (!(magnitude > kMotionThreshold)) return false;
    const uint32_t team = load<uint32_t>(player + kTeamPointer);
    return (load<uint32_t>(team + kTeamModeFlagsOffset) & kTeamModeMask) != 0;
}

// Next 16-bit angle for the player: the team's angle word is snapped to a coarse step and the player's angle (+0x10)
// moves towards it, by at most 0x3FFF per call.
uint32_t angle_step_to_snap(uint32_t player, uint32_t match) {
    const uint32_t team = load<uint32_t>(match + kTeamPointer);
    const int32_t source = load<int32_t>(team + kTeamAngleSource);
    const int32_t snapStep = source >= 0 ? kAngleSnap : -kAngleSnap;
    int32_t target = static_cast<int32_t>(static_cast<uint32_t>(source) + static_cast<uint32_t>(snapStep)) &
                     kAngleSnapMask;
    const int32_t current = load<int32_t>(player + kPlayerAngle);
    const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(target) - static_cast<uint32_t>(current));
    const int32_t distance = difference >= 0 ? difference : -difference;
    if (distance >= kMaxAngleStep) {
        target = static_cast<int32_t>(static_cast<uint32_t>(current) +
                                      static_cast<uint32_t>(difference > 0 ? kMaxAngleStep : -kMaxAngleStep));
    }
    return static_cast<uint16_t>(target);
}

// Writes the average of two slots' metrics (or the single metric when both indices of a pair table row agree) to
// `out` and returns 1, provided the player's mask word has a bit in common with the second slot's mask; otherwise
// returns 0 and writes nothing.
int32_t pair_metric(uint32_t player, uint32_t pairIndex, uint32_t out) {
    const uint32_t entry = kPairTable + pairIndex * 8;
    const uint32_t second = load<uint32_t>(entry + 4);
    const uint32_t mask = load<uint32_t>(kSlotMaskTable + second * 4);
    if ((mask & load<uint32_t>(player + kPlayerMask)) == 0) return 0;
    const uint32_t first = load<uint32_t>(entry);
    float metric = load<float>(player + kSlotArray + first * kSlotStride + kSlotMetric);
    if (first != second) {
        const float other = load<float>(player + kSlotArray + second * kSlotStride + kSlotMetric);
        const float sum = metric + other;
        metric = sum * kHalf;
    }
    store<float>(out, metric);
    return 1;
}

// Looks up three bytes (stored at +0x2C..+0x2E of the player) for the other record's key (byte +0x0D). The list is
// chosen by a code from the other record (byte +0x10) - code 0x25 is first remapped to 0x26 or 0x27 from two globals -
// and holds 4-byte entries {key + 1, a, b, c} ending with 0xFF; the last entry whose key matches wins.
void lookup_triple(uint32_t player, uint32_t other) {
    constexpr uint32_t kCodeOffset = 0x10;
    constexpr uint32_t kKeyOffset = 0x0D;
    constexpr uint32_t kIndexOffset = 0x0E;
    constexpr uint8_t kRemappedCode = 0x25;
    constexpr uint32_t kIndexedWords = 0x0C2C023C;  // word per index byte; zero selects the remap
    constexpr uint32_t kModeWord = 0x0C2C0244;      // 1 selects code 0x27, anything else 0x26
    constexpr uint32_t kListTable = 0x0C12D588;     // pointers to the entry lists, indexed by code
    constexpr int8_t kListEnd = -1;

    int32_t code = load<int8_t>(other + kCodeOffset);
    if (static_cast<uint8_t>(code) == kRemappedCode) {
        const int32_t index = load<int8_t>(other + kIndexOffset);
        if (load<uint32_t>(kIndexedWords + index * 4) == 0) code = load<uint32_t>(kModeWord) == 1 ? 0x27 : 0x26;
    }
    store<uint8_t>(player + 0x2E, 0);
    store<uint8_t>(player + 0x2D, 0);
    store<uint8_t>(player + 0x2C, 0);
    uint32_t entry = load<uint32_t>(kListTable + static_cast<uint8_t>(code) * 4);
    while (load<int8_t>(entry) != kListEnd) {
        if (load<int8_t>(other + kKeyOffset) == load<int8_t>(entry) - 1) {
            store<uint8_t>(player + 0x2C, load<uint8_t>(entry + 1));
            store<uint8_t>(player + 0x2D, load<uint8_t>(entry + 2));
            store<uint8_t>(player + 0x2E, load<uint8_t>(entry + 3));
        }
        entry += 4;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C068F28, player_sync_state_flag, game::player::sync_state_flag_0xc5)
VS2_GAME_FUNCTION(0x0C068FF4, player_pair_positions, game::player::pair_positions)
VS2_GAME_FUNCTION(0x0C07BD40, player_pair_metric, game::player::pair_metric)
VS2_GAME_FUNCTION(0x0C07E502, ai_lookup_state_triple, game::player::lookup_triple)
VS2_GAME_FUNCTION(0x0C07EB04, player_check_motion_flag, game::player::motion_flag)
VS2_GAME_FUNCTION(0x0C07EC1E, player_angle_step_to_snap, game::player::angle_step_to_snap)
