// Replay blocks: 27 records of 768 bytes whose fields are regrouped before they are copied into the replay buffer.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kRecordBytes = 768, kRecordCount = 27;
constexpr uint32_t kBlockBytes = kRecordBytes * kRecordCount;

// How a slice is copied (each size has its own routine in the original; the memory result is the same).
enum class Copy { Struct, Words, Bytes };

// The 15 slices that make up a record: `packed` is where a slice sits in the regrouped record, `original` where
// it comes from in the stored one. Together they cover all 768 bytes.
struct Slice {
    uint32_t packed, original, bytes;
    Copy copy;
};
constexpr Slice kSlices[] = {
    {0, 0, 12, Copy::Struct},     {12, 12, 12, Copy::Struct},   {24, 140, 12, Copy::Struct},
    {36, 152, 12, Copy::Struct},  {48, 372, 12, Copy::Struct},  {60, 384, 12, Copy::Struct},
    {72, 512, 12, Copy::Struct},  {84, 524, 12, Copy::Struct},  {96, 24, 116, Copy::Words},
    {212, 164, 116, Copy::Words}, {328, 396, 116, Copy::Words}, {444, 536, 116, Copy::Words},
    {560, 280, 92, Copy::Words},  {652, 652, 92, Copy::Words},  {744, 744, 24, Copy::Bytes},
};

void copy_slice(const Slice& slice, uint32_t destination, uint32_t source) {
    switch (slice.copy) {
        case Copy::Struct: copy_struct_words(destination, source, slice.bytes); break;
        case Copy::Words: copy_words_unrolled(destination, source, slice.bytes); break;
        case Copy::Bytes: copy_bytes(destination, source, slice.bytes); break;
    }
}

}  // namespace

// Regroups the 27 replay records of `block` through a scratch copy on the stack: every record is gathered slice by
// slice into the scratch (packed order), then the scratch is copied back over the block slice by slice.
void replay_block_regroup(uint32_t block) {
    constexpr uint32_t kSavedBytes = 8;   // saved register and pr
    constexpr uint32_t kScratchAt = 4;    // the word at 0 holds the scratch's address
    GuestFrame frame(kSavedBytes + kScratchAt + kBlockBytes);
    const uint32_t scratch = frame[kScratchAt];
    store<uint32_t>(frame[0], scratch);
    const uint32_t scratch_end = scratch + kBlockBytes;
    uint32_t packed = scratch;
    uint32_t stored = block;
    for (; packed < scratch_end; packed += kRecordBytes, stored += kRecordBytes) {
        for (const Slice& slice : kSlices) copy_slice(slice, packed + slice.packed, stored + slice.original);
    }
    packed = load<uint32_t>(frame[0]);
    stored = block;
    for (; packed < scratch_end; packed += kRecordBytes, stored += kRecordBytes) {
        for (const Slice& slice : kSlices) copy_slice(slice, stored + slice.packed, packed + slice.packed);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C117668, replay_block_regroup, game::engine::replay_block_regroup)
