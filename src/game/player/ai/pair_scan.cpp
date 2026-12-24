// Scans the player pairs (0..16) an AI record may use and picks the first whose metric is close to the player's
// reference value, then hands it to the pass logic. Pair masks, references and tolerances are the same tables
// player_ai_check_pair_metrics (ai/frame.cpp) reads. The context (r14) is the match context.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/ai/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairMasks = 0x0C192AAC;      // word per pair number (1 << pair)
constexpr uint32_t kPairTolerance = 0x0C192958;  // float per pair number
constexpr int32_t kPairCount = 17;

constexpr uint32_t kContextRecord = 40;          // match context: record with per-player tables
constexpr uint32_t kRecordMasks = 496;           // words indexed by a player's s8 +12: pairs still allowed
constexpr uint32_t kRecordReference = 672;       // floats indexed the same way

constexpr uint32_t kPlayerIndex = 12;            // s8: index into the context record's tables

// Fields of the AI record.
constexpr uint32_t kAiPosture = 138;             // u8: 15 and 16 score the pass option
constexpr uint32_t kAiPair = 192;                // word: the pair chosen last

}  // namespace

// ai_scan_pairs @0C06E7D4: walks pairs 0..16 while the remaining mask (the player's mask word, read once) has bits.
// For a pair allowed by the current mask word whose metric exists: when |reference - metric| is below the pair's
// tolerance the pair is taken and the walk ends, otherwise its bit is dropped from the remaining mask. With a pair
// taken: ai_mark_target(record, player), and when the pair differs from the record's last one (+192) the posture
// (+138) picks ai_pair_launch_posture_15_16 (15, 16) or ai_pair_launch_general, and +192 becomes the pair.
void ai_scan_pairs(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint8_t kPosturePassA = 16, kPosturePassB = 15;

    const auto table_offset = [&]() {
        return 4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)));
    };
    uint32_t remaining =
        load<uint32_t>(load<uint32_t>(context.address + kContextRecord) + kRecordMasks + table_offset());
    uint32_t foundSlot = 0;

    uint32_t chosen = 0;
    for (int32_t pair = 0; remaining != 0 && pair < kPairCount; ++pair) {
        const uint32_t offsetSlot = 4 * static_cast<uint32_t>(pair);
        const uint32_t allowed =
            load<uint32_t>(load<uint32_t>(context.address + kContextRecord) + kRecordMasks + table_offset());
        if ((allowed & load<uint32_t>(kPairMasks + offsetSlot)) == 0) continue;
        float metricSlot = 0.0f;
        if (call::player_pair_metric(player, static_cast<uint32_t>(pair), metricSlot) == 0) continue;
        const float reference =
            load<float>(load<uint32_t>(context.address + kContextRecord) + kRecordReference + table_offset());
        const float off_by = std::fabs(reference - metricSlot);
        if (load<float>(kPairTolerance + offsetSlot) > off_by) {
            chosen = static_cast<uint32_t>(pair);
            foundSlot = 1;
            remaining = 0;
        } else {
            remaining ^= 1u << pair;
        }
    }

    if (foundSlot == 0) return;
    call::ai_mark_target(record, player);
    if (load<uint32_t>(record + kAiPair) == chosen) return;
    const uint8_t posture = load<uint8_t>(record + kAiPosture);
    if (posture == kPosturePassA || posture == kPosturePassB)
        call::ai_pair_launch_posture_15_16(record, player, chosen);
    else
        call::ai_pair_launch_general(record, player, chosen);
    store<uint32_t>(record + kAiPair, chosen);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06E7D4, ai_scan_pairs, game::player::ai_scan_pairs)
