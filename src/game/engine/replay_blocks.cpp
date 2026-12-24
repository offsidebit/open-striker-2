// Replay blocks: 27 records of 768 bytes whose fields are regrouped before they are copied into the replay buffer.
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kRecordBytes = 768, kRecordCount = 27;
constexpr uint32_t kBlockBytes = kRecordBytes * kRecordCount;

// The 15 slices that make up a record: `packed` is where a slice sits in the regrouped record, `original` where
// it comes from in the stored one. Together they cover all 768 bytes.
struct Slice {
    uint32_t packed, original, bytes;
};
constexpr Slice kSlices[] = {
    {0, 0, 12}, {12, 12, 12}, {24, 140, 12}, {36, 152, 12}, {48, 372, 12}, {60, 384, 12}, {72, 512, 12},
    {84, 524, 12}, {96, 24, 116}, {212, 164, 116}, {328, 396, 116}, {444, 536, 116}, {560, 280, 92}, {652, 652, 92},
    {744, 744, 24},
};

}  // namespace

// Regroups the 27 replay records of `block`, each through a copy of itself.
void replay_block_regroup(uint32_t block) {
    uint8_t* record = g_ram + (block & (kRamSize - 1));
    for (const uint8_t* const end = record + kBlockBytes; record < end; record += kRecordBytes) {
        uint8_t original[kRecordBytes];
        std::memcpy(original, record, kRecordBytes);
        for (const Slice& slice : kSlices) std::memcpy(record + slice.packed, original + slice.original, slice.bytes);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C117668, replay_block_regroup, game::engine::replay_block_regroup)
