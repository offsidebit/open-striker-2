// Per-frame transform pass over the 16 object records at 0x0C1AC6B4.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kModeWord = 0x0C18A790;       // signed word: > 0 selects the multi-record mode
constexpr uint32_t kRecords = 0x0C1AC6B4;        // 16 records of 176 bytes; word +0 > 0 marks one as active
constexpr uint32_t kRecordSize = 176;
constexpr int kRecordCount = 16;
constexpr uint32_t kDirectionInOffset = 64;      // vector rotated by the current matrix ...
constexpr uint32_t kDirectionOutOffset = 104;    // ... into here
constexpr uint32_t kSecondInOffset = 52;         // second transform (0x0C028730) input ...
constexpr uint32_t kSecondOutOffset = 92;        // ... and output

constexpr uint32_t kTransformDirection = 0x0C028790;  // gfx_mtx_transform_dir(in, out)
constexpr uint32_t kSecondTransform = 0x0C028730;     // (in, out); not identified

// The pass leaves three words in the GBR-relative data area (the block the
// global base register points at): two function addresses and a mode value.
constexpr uint32_t kGbrHookA = 16;
constexpr uint32_t kGbrHookB = 20;
constexpr uint32_t kGbrMode = 12;
constexpr uint32_t kSingleHookA = 0x0C045D00;
constexpr uint32_t kSingleHookB = 0x0C028480;
constexpr uint32_t kMultiHookA = 0x0C045E40;
constexpr uint32_t kMultiHookB = 0x0C028420;
constexpr uint32_t kMultiMode = 0x80;

}  // namespace

// In multi-record mode transforms the direction (and the second vector) of
// every active record, otherwise only of the first record; then installs the
// matching hook addresses in the GBR-relative block.
void update_object_transforms() {
    if (load<int32_t>(kModeWord) > 0) {
        GuestFrame frame(12);  // saved r13, r14 and pr
        uint32_t record = kRecords;
        for (int i = 0; i < kRecordCount; ++i, record += kRecordSize) {
            if (load<int32_t>(record) <= 0) continue;
            call_game<void>(kTransformDirection, record + kDirectionInOffset, record + kDirectionOutOffset,
                            ContextPointer{record});
            call_game<void>(kSecondTransform, record + kSecondInOffset, record + kSecondOutOffset,
                            ContextPointer{record});
        }
        store<uint32_t>(g_cpu.gbr + kGbrHookA, kMultiHookA);
        store<uint32_t>(g_cpu.gbr + kGbrHookB, kMultiHookB);
        store<uint32_t>(g_cpu.gbr + kGbrMode, kMultiMode);
    } else {
        GuestFrame frame(4);  // pr
        call::gfx_mtx_transform_dir(kRecords + kDirectionInOffset, kRecords + kDirectionOutOffset);
        store<uint32_t>(g_cpu.gbr + kGbrHookA, kSingleHookA);
        store<uint32_t>(g_cpu.gbr + kGbrHookB, kSingleHookB);
        store<uint32_t>(g_cpu.gbr + kGbrMode, 0);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C045680, object_transforms_update, game::engine::update_object_transforms)
