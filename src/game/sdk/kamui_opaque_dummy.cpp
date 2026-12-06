// kmiSetOpaqueDummy (Kamui, libninja): puts the library's dummy opaque object at the write position of the opaque
// list, so the list is never empty.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {

// Copies the four 32-byte parameters at 0C18AB7C into the opaque list (list 0 of the write pointers at
// *0C20F398) through the store queues - QACR0/1 aimed at the list's area, one sq_copy_vertex_block and one `pref`
// flush per parameter - and advances the list's write pointer by the 128 bytes.
void kmi_set_opaque_dummy() {
    constexpr uint32_t kListAddresses = 0x0C20F398;   // pointer to the TA lists' write pointers
    constexpr uint32_t kDummyObject = 0x0C18AB7C;     // four 32-byte TA parameters
    constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;   // QACR0/1
    constexpr uint32_t kQueueAreaShift = 24;
    constexpr uint32_t kStoreQueueBase = 0xE0000000, kStoreQueueOffsetMask = 0x03FFFFFF;
    constexpr uint32_t kCopyBlock = 0x0C058A20;       // sq_copy_vertex_block(destination, source, bytes)
    constexpr uint32_t kBlockBytes = 32, kBlockCount = 4;
    GuestFrame frame(20);   // r11-r14 and pr

    const uint32_t target = load<uint32_t>(load<uint32_t>(kListAddresses));
    store<uint32_t>(kQueueAreaControl0, target >> kQueueAreaShift);
    store<uint32_t>(kQueueAreaControl1, target >> kQueueAreaShift);
    uint32_t queue = (target & kStoreQueueOffsetMask) | kStoreQueueBase;
    uint32_t source = kDummyObject;
    for (uint32_t block = 0; block < kBlockCount; ++block) {
        call_game(kCopyBlock, queue, source, kBlockBytes);
        mem_pref(queue);
        queue += kBlockBytes;
        source += kBlockBytes;
    }
    const uint32_t writePointer = load<uint32_t>(kListAddresses);
    store<uint32_t>(writePointer, load<uint32_t>(writePointer) + kBlockCount * kBlockBytes);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04B8A0, kmiSetOpaqueDummy, game::sdk::kmi_set_opaque_dummy)
