// Set-up of the replay work data: two prepared blocks copied into the work buffer, the goal
// record cleared and the halfword table that follows the replay flag rebuilt.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kWorkBufferPointer = 0x0C2B956C;  // word: address of the work buffer
constexpr uint32_t kFirstDestination = 768;          // work buffer offsets of the two copies
constexpr uint32_t kSecondDestination = 22272;
constexpr uint32_t kFirstSource = 0x0C17FE00;
constexpr uint32_t kSecondSource = 0x0C184F00;
constexpr int kBlockWords = 5184;                    // 20736 bytes each
constexpr uint32_t kPrepareBlock = 0x0C117668;       // (block): prepares a source block in place

constexpr uint32_t kReplayFlag = 0x0C29E168;         // byte
constexpr uint32_t kGoalRecord = 0x0C29E1A0;         // the last goal's record
constexpr uint32_t kGoalRecordBytes = 2760;
constexpr uint32_t kFillWords = 0x0C10CD8E;          // mem_fill_u32(destination, value, bytes)

// Halfword table at 0C29E170: entries 0..6 step by 400, entries 7..10 by 192 from 2800, and
// entries 11 and 12 copied from the first halves of the two source pairs below.
constexpr uint32_t kTable = 0x0C29E170;
constexpr int kFirstSteps = 7;
constexpr uint32_t kFirstStep = 400;
constexpr int kSecondEnd = 11;
constexpr uint32_t kSecondBias = 65529;  // (index + 65529) * 192 + 2800, kept in 16 bits
constexpr uint32_t kSecondStep = 192;
constexpr uint32_t kSecondBase = 2800;
constexpr uint32_t kPairs = 0x0C140E7C;              // pairs of halfwords
constexpr uint32_t kGoalRecordPairStart = 1320, kGoalRecordPairEnd = 1560, kGoalRecordPairStride = 120;

constexpr uint32_t kClearedWords = 0x0C285490;       // four words
constexpr int kClearedWordCount = 4;

}  // namespace

// The original saves and restores MACL around its unsigned multiplications, so the caller's
// MACL is kept (SavedMacl).
void replay_init_buffers() {
    SavedMacl macl;
    GuestFrame frame(24);  // four saved registers, pr and MACL
    const uint32_t first = load<uint32_t>(kWorkBufferPointer) + kFirstDestination;
    const uint32_t second = load<uint32_t>(kWorkBufferPointer) + kSecondDestination;
    call_game(kPrepareBlock, kFirstSource);
    call_game(kPrepareBlock, kSecondSource);
    for (int i = 0; i < kBlockWords; ++i) {
        store<uint32_t>(first + 4 * i, load<uint32_t>(kFirstSource + 4 * i));
        store<uint32_t>(second + 4 * i, load<uint32_t>(kSecondSource + 4 * i));
    }

    store<uint8_t>(kReplayFlag, 0);
    call_game(kFillWords, kGoalRecord, 0, kGoalRecordBytes);

    for (int i = 0; i < kFirstSteps; ++i) store<uint16_t>(kTable + 2 * i, static_cast<uint16_t>(kFirstStep * i));
    for (int i = kFirstSteps; i < kSecondEnd; ++i) {
        store<uint16_t>(kTable + 2 * i, static_cast<uint16_t>((i + kSecondBias) * kSecondStep + kSecondBase));
    }
    uint32_t entry = kTable + 2 * kSecondEnd;
    uint32_t pair = kPairs;
    for (uint32_t offset = kGoalRecordPairStart; offset < kGoalRecordPairEnd; offset += kGoalRecordPairStride) {
        store<int16_t>(kGoalRecord + offset, load<int16_t>(pair + 2));
        store<int16_t>(entry, load<int16_t>(pair));
        entry += 2;
        pair += 4;
    }

    for (int i = 0; i < kClearedWordCount; ++i) store<uint32_t>(kClearedWords + 4 * i, 0);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0CDA28, replay_init_buffers, game::engine::replay_init_buffers)
