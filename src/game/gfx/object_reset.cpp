// Resetting a 4096-byte player/object record before it is set up again.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {

// Clears the whole record except its first two words and the index byte at +12, then gives the fields that must
// not start at zero their values: the per-index block pointer (+100 = 0C2CB198 + index * 2048), the animation
// (player_anim_set with animation 0, flags 80 and rates 1, 1), and 1.0 in the 22 scale triples from +1248 and the
// 22 floats from +1512. A handful of bytes, words and floats are stored as zero again after the clear, as the
// original does. Continues into the vector set-up at 0C0DA3DC with the record (the original falls through).
void obj_reset_keep_header(uint32_t record) {
    constexpr uint32_t kRecordBytes = 4096;
    constexpr uint32_t kFillWords = 0x0C10CD8E;          // mem_fill_u32(destination, value, bytes)
    constexpr uint32_t kAnimSet = 0x0C0DA4E0;            // player_anim_set_0c0da4e0(record, anim, flags, a, b)
    constexpr uint32_t kSetupVectors = 0x0C0DA3DC;       // player_pose_record_init(record)
    constexpr uint32_t kIndex = 12;                      // s8
    constexpr uint32_t kIndexBlock = 100, kIndexBlocks = 0x0C2CB198;
    constexpr int kIndexBlockShift = 11;                 // 2048-byte blocks
    constexpr uint32_t kAnimFlags = 80;
    constexpr uint32_t kTriples = 1248, kTriplesEnd = kTriples + 264, kSingles = 1512;
    constexpr float kOne = 1.0f;
    {
        GuestFrame frame(24);   // r13, fr15, pr and 12 bytes of locals
        const uint32_t first = load<uint32_t>(record + 0), second = load<uint32_t>(record + 4);
        const int8_t index = load<int8_t>(record + kIndex);
        call_game(kFillWords, record, 0u, kRecordBytes);
        store<uint32_t>(record + 0, first);
        store<uint32_t>(record + 4, second);
        store<int8_t>(record + kIndex, index);

        for (const uint32_t byte : {20u, 3774u, 19u, 18u, 17u}) store<uint8_t>(record + byte, 0);
        store<uint32_t>(record + 48, 0);
        store<uint32_t>(record + 44, 0);
        for (const uint32_t word : {1164u, 1160u, 1200u, 1196u, 1144u, 1140u, 1136u}) store<float>(record + word, 0.0f);
        store<uint32_t>(record + 1244, 0);

        const int32_t blockIndex = load<int8_t>(record + kIndex);
        store<uint32_t>(record + kIndexBlock, (static_cast<uint32_t>(blockIndex) << kIndexBlockShift) + kIndexBlocks);
        call_game(kAnimSet, record, 0u, kAnimFlags, kOne, kOne);

        uint32_t single = record + kSingles;
        for (uint32_t triple = record + kTriples; triple < record + kTriplesEnd; triple += 12, single += 4) {
            store<float>(triple + 8, kOne);
            store<float>(triple + 4, kOne);
            store<float>(triple + 0, kOne);
            store<float>(single, kOne);
        }
    }
    tail_call_game(kSetupVectors, record);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0DA320, obj_reset_keep_header, game::gfx::obj_reset_keep_header)
