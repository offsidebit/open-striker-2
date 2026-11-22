// Exchange of the two sides' data when the teams change ends.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "sh4ctx.h"

namespace vs2::game::player {
namespace {

template <typename T>
void swap_in_guest(uint32_t a, uint32_t b) {
    const T first = load<T>(a);
    const T second = load<T>(b);
    store<T>(a, second);
    store<T>(b, first);
}

}  // namespace

// Swaps the two halves of five 80-byte records at 0x0C2E65BC (the second half starts 40 bytes in): the bytes at +0 and
// +2..+5 of each half and its ten halfwords from +20 on. Then it swaps the two three-byte groups at 0x0C2E65B4 and the
// two bytes at 0x0C2E674D.
void match_swap_side_records() {
    constexpr uint32_t kRecords = 0x0C2E65BC, kRecordCount = 5, kRecordSize = 80, kHalfSize = 40;
    constexpr uint32_t kByteFirst = 2, kByteLast = 5, kHalfwordsFrom = 20, kHalfwordsEnd = 20;
    constexpr uint32_t kTripleBase = 0x0C2E65B4, kTripleSize = 3;
    constexpr uint32_t kPairBase = 0x0C2E674D;
    for (uint32_t index = 0; index < kRecordCount; ++index) {
        const uint32_t home = kRecords + kRecordSize * index;
        const uint32_t away = home + kHalfSize;
        swap_in_guest<uint8_t>(home, away);
        for (uint32_t offset = kByteFirst; offset <= kByteLast; ++offset) {
            swap_in_guest<uint8_t>(home + offset, away + offset);
        }
        for (uint32_t offset = 0; offset < kHalfwordsEnd; offset += 2) {
            swap_in_guest<uint16_t>(home + kHalfwordsFrom + offset, away + kHalfwordsFrom + offset);
        }
    }
    for (uint32_t offset = 0; offset < kTripleSize; ++offset) {
        swap_in_guest<uint8_t>(kTripleBase + offset, kTripleBase + kTripleSize + offset);
    }
    swap_in_guest<uint8_t>(kPairBase, kPairBase + 1);
}

// Exchanges the two team records the context points to (+76 and +80) and turns the sides' data around: the pointers
// are swapped, then on the records (named by their new positions) the bytes +0, +1 and +48 are flipped between 0 and
// 1 and the floats +52, +744 and +752 negated; the eleven words +4..+44, the halfword +56 and the bytes +58/+59 and
// +60/+61 are exchanged. Four entries each of the floats at +64 and +104 follow: the first record takes the second
// one's value as it is and the second takes the first one's truncated to a whole number; the words from +80 and the
// halfwords from +96 are exchanged.
void team_swap_sides(ContextPointer context) {
    constexpr uint32_t kCtxTeams = 76;
    constexpr uint32_t kFlagA = 0, kFlagB = 1, kFlagC = 48, kNegatedFloat = 52, kHalfword = 56;
    constexpr uint32_t kMirrorA = 744, kMirrorB = 752;
    constexpr uint32_t kWordsFrom = 4, kWordCount = 11, kBytesA = 58, kBytesB = 60, kBytePairs = 2;
    constexpr uint32_t kFloatsA = 64, kWordsB = 80, kHalfwordsB = 96, kFloatsB = 104, kFloatEntries = 4;
    const float kFlip = -1.0f;
    const uint32_t slots = context.address + kCtxTeams;
    const uint32_t first = load<uint32_t>(slots);
    store<uint32_t>(slots, load<uint32_t>(slots + 4));
    store<uint32_t>(slots + 4, first);
    const uint32_t home = load<uint32_t>(slots);
    const uint32_t away = load<uint32_t>(slots + 4);

    for (uint32_t offset : {kFlagA, kFlagB}) {
        store<uint8_t>(home + offset, static_cast<uint8_t>(load<int8_t>(home + offset) ^ 1));
        store<uint8_t>(away + offset, static_cast<uint8_t>(load<int8_t>(away + offset) ^ 1));
    }
    store<uint8_t>(home + kFlagC, static_cast<uint8_t>(load<int8_t>(home + kFlagC) ^ 1));
    store<uint8_t>(away + kFlagC, static_cast<uint8_t>(load<int8_t>(away + kFlagC) ^ 1));
    store<float>(home + kNegatedFloat, load<float>(home + kNegatedFloat) * kFlip);
    store<float>(away + kNegatedFloat, load<float>(away + kNegatedFloat) * kFlip);
    swap_in_guest<uint16_t>(home + kHalfword, away + kHalfword);
    for (uint32_t offset : {kMirrorA, kMirrorB}) {
        store<float>(home + offset, load<float>(home + offset) * kFlip);
        store<float>(away + offset, load<float>(away + offset) * kFlip);
    }
    for (uint32_t index = 0; index < kWordCount; ++index) {
        swap_in_guest<uint32_t>(home + kWordsFrom + 4 * index, away + kWordsFrom + 4 * index);
    }
    for (uint32_t index = 0; index < kBytePairs; ++index) {
        swap_in_guest<uint8_t>(home + kBytesA + index, away + kBytesA + index);
        swap_in_guest<uint8_t>(home + kBytesB + index, away + kBytesB + index);
    }
    // The first record takes the other's float as stored; the other one gets the first's value cut to an integer.
    const auto exchange_truncating = [&](uint32_t offset) {
        const uint32_t whole = op_ftrc(load<float>(home + offset));
        store<float>(home + offset, load<float>(away + offset));
        store<float>(away + offset, static_cast<float>(static_cast<int32_t>(whole)));
    };
    for (uint32_t index = 0; index < kFloatEntries; ++index) {
        exchange_truncating(kFloatsA + 4 * index);
        swap_in_guest<uint32_t>(home + kWordsB + 4 * index, away + kWordsB + 4 * index);
        swap_in_guest<uint16_t>(home + kHalfwordsB + 2 * index, away + kHalfwordsB + 2 * index);
        exchange_truncating(kFloatsB + 4 * index);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BD5F8, match_swap_side_records, game::player::match_swap_side_records)
VS2_GAME_FUNCTION(0x0C1026E4, team_swap_sides, game::player::team_swap_sides)
