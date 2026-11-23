// Scans the player pairs (0..16) an AI record may use and picks the first whose metric is close to the player's
// reference value, then hands it to the pass logic. Pair masks, references and tolerances are the same tables
// player_ai_check_pair_metrics (ai/frame.cpp) reads. The context (r14) is the match context.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairMetric = 0x0C07BD40;     // player_pair_metric(player, pair, &out) -> 1 when written
constexpr uint32_t kMarkTarget = 0x0C06F740;     // ai_mark_target(record, player)
constexpr uint32_t kScorePassOption = 0x0C06F3EA;   // ai_pair_launch_posture_15_16(record, player, pair)
constexpr uint32_t kSelectReceiver = 0x0C06E8DC;    // ai_pair_launch_general(record, player, pair)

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

    // Six saved registers, the return address and four locals: the record (+0), the metric (+4), the pair's table
    // offset (+8) and the "found" flag (+12).
    GuestFrame frame(44);
    const uint32_t record_slot = frame[0], metric_slot = frame[4], offset_slot = frame[8], found_slot = frame[12];
    store<uint32_t>(record_slot, record);
    const auto table_offset = [&]() {
        return 4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerIndex)));
    };
    uint32_t remaining =
        load<uint32_t>(load<uint32_t>(context.address + kContextRecord) + kRecordMasks + table_offset());
    store<uint32_t>(found_slot, 0);

    uint32_t chosen = 0;
    for (int32_t pair = 0; remaining != 0 && pair < kPairCount; ++pair) {
        store<uint32_t>(offset_slot, 4 * static_cast<uint32_t>(pair));
        const uint32_t allowed =
            load<uint32_t>(load<uint32_t>(context.address + kContextRecord) + kRecordMasks + table_offset());
        if ((allowed & load<uint32_t>(kPairMasks + load<uint32_t>(offset_slot))) == 0) continue;
        if (call_game<int32_t>(kPairMetric, player, static_cast<uint32_t>(pair), metric_slot) == 0) continue;
        const float reference =
            load<float>(load<uint32_t>(context.address + kContextRecord) + kRecordReference + table_offset());
        const float off_by = std::fabs(reference - load<float>(metric_slot));
        if (load<float>(kPairTolerance + load<uint32_t>(offset_slot)) > off_by) {
            chosen = static_cast<uint32_t>(pair);
            store<uint32_t>(found_slot, 1);
            remaining = 0;
        } else {
            remaining ^= 1u << pair;
        }
    }

    if (load<uint32_t>(found_slot) == 0) return;
    call_game<void>(kMarkTarget, load<uint32_t>(record_slot), player);
    if (load<uint32_t>(load<uint32_t>(record_slot) + kAiPair) == chosen) return;
    const uint8_t posture = load<uint8_t>(load<uint32_t>(record_slot) + kAiPosture);
    if (posture == kPosturePassA || posture == kPosturePassB)
        call_game<void>(kScorePassOption, load<uint32_t>(record_slot), player, chosen);
    else
        call_game<void>(kSelectReceiver, load<uint32_t>(record_slot), player, chosen);
    store<uint32_t>(load<uint32_t>(record_slot) + kAiPair, chosen);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06E7D4, ai_scan_pairs, game::player::ai_scan_pairs)
