// Katana SDK (libninja) entry points: the vertex strip submitters that copy vertex data through a store queue into
// the TA command list, the free texture memory query and the display frame buffer stop.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;   // QACR0/1
constexpr uint32_t kQueueAreaShift = 24;
constexpr uint32_t kStoreQueueBase = 0xE0000000, kStoreQueueOffsetMask = 0x03FFFFFF;
constexpr uint32_t kCopyBlock = 0x0C058A20;       // sq_copy_vertex_block(destination, source, bytes)
constexpr uint32_t kFullBlockBytes = 64, kQueueBytes = 32;
constexpr uint32_t kStripOwnerWord = 0x0C20F38C;  // word kmSetVertex stores its third argument in

constexpr uint32_t kFreeMemoryList = 0x0C055500;  // tex_get_free_memory_list(a, b, c, d) with four output words
constexpr uint32_t kPvrWriteReg = 0x0C058AC4;     // pvr_write_reg(register offset, value)
constexpr uint32_t kResetTaState = 0x0C05150E;    // ta_reset_state()
constexpr uint32_t kSoftResetTaCore = 0x0C057160; // pvr_soft_reset_ta_core()
constexpr uint32_t kFramebufferControl = 0x0C23A924, kDisplayControl = 0x0C23A960, kFrameCounter = 0x0C23A9CC;
constexpr uint32_t kStopFlag = 0x0C23A904;
constexpr uint32_t kRegisterFramebuffer = 68, kRegisterDisplay = 232;
constexpr uint32_t kDisplayBit = 8;

// Points both store-queue area registers at the list write position, copies `bytes` bytes of vertex data from
// `source` into the queue and flushes it (twice for a 64-byte copy: both 32-byte queues).
void copy_to_queue(uint32_t writePosition, uint32_t source, uint32_t bytes) {
    store<uint32_t>(kQueueAreaControl0, writePosition >> kQueueAreaShift);
    store<uint32_t>(kQueueAreaControl1, writePosition >> kQueueAreaShift);
    uint32_t queue = (kStoreQueueOffsetMask & writePosition) | kStoreQueueBase;
    call_game(kCopyBlock, queue, source, bytes);
    mem_pref(queue);
    if (bytes == kFullBlockBytes) {
        queue += kQueueBytes;
        mem_pref(queue);
    }
}

}  // namespace

// kmStartVertexStrip @0C0515E0(strip): `strip` is {write positions, source pointer, pointer to {list index, byte
// count}}; copies the source's `count` bytes to the list. Returns 0.
uint32_t km_start_vertex_strip(uint32_t strip) {
    GuestFrame frame(20);   // r14, r13, r12, pr and the list's slot
    const uint32_t request = load<uint32_t>(strip + 8);
    const uint32_t slotWord = load<uint32_t>(request);
    const uint32_t bytes = load<uint32_t>(request + 4);
    const uint32_t slot = slotWord << 2;
    store<uint32_t>(frame[0], slot);
    const uint32_t table = load<uint32_t>(strip);
    const uint32_t source = load<uint32_t>(strip + 4);
    const uint32_t writePosition = load<uint32_t>(slot + table);
    copy_to_queue(writePosition, source, bytes);
    const uint32_t advance = (bytes >> 2) << 2;
    const uint32_t listBase = load<uint32_t>(strip);
    const uint32_t address = load<uint32_t>(frame[0]) + listBase;
    store<uint32_t>(address, load<uint32_t>(address) + advance);
    return 0;
}

// kmSetVertex @0C051644(strip, source, owner, bytes): as kmStartVertexStrip for the list the first word of the
// request designates and `bytes` of vertex data at `source`; also stores `owner` in the word at 0C20F38C. Returns 0.
uint32_t km_set_vertex(uint32_t strip, uint32_t source, uint32_t owner, uint32_t bytes) {
    GuestFrame frame(20);   // r14, r13, r12, pr and the list's slot
    store<uint32_t>(kStripOwnerWord, owner);
    const uint32_t slot = load<uint32_t>(load<uint32_t>(strip + 8)) << 2;
    store<uint32_t>(frame[0], slot);
    const uint32_t writePosition = load<uint32_t>(slot + load<uint32_t>(strip));
    copy_to_queue(writePosition, source, bytes);
    const uint32_t advance = static_cast<uint32_t>(static_cast<int32_t>(bytes) >> 2) << 2;
    const uint32_t listBase = load<uint32_t>(strip);
    const uint32_t address = load<uint32_t>(frame[0]) + listBase;
    store<uint32_t>(address, load<uint32_t>(address) + advance);
    return 0;
}

// tex_get_free_memory_list @0C055500(firstBank, secondBank, inBlocks, largest): adds up what is left of the texture
// memory. Each of the two banks has a list of free pieces and one of used pieces, of which those without flag 4 can
// be taken back; the third list holds the blocks shared by small textures, whose empty cells count by the block's
// kind. *largest is the biggest piece of either bank. Returns 0.
uint32_t tex_free_memory_list(uint32_t firstBank, uint32_t secondBank, uint32_t inBlocks, uint32_t largest) {
    constexpr uint32_t kFirstBank = 0x0C18AE1C, kSecondBank = kFirstBank + 20;  // used list, ..., free list at +8
    constexpr uint32_t kBlockList = 0x0C18AE44;                 // word: first shared block
    constexpr uint32_t kBankFreeList = 8;
    constexpr uint32_t kPieceNext = 8, kPieceSize = 16;         // of a piece; its flags are the u16 at +0
    constexpr uint32_t kPieceKept = 4;
    constexpr uint32_t kBlockNext = 4, kBlockCells = 12;        // of a shared block; its kind is in the u16 at +0
    struct CellKind {
        uint32_t count, bytes;
    };
    constexpr CellKind kCells[9] = {{0, 0},   {16, 144}, {16, 160}, {16, 192}, {16, 224},
                                    {8, 512}, {4, 864},  {2, 2048}, {1, 3424}};
    struct Bank {
        uint32_t free = 0, reclaimable = 0;
        int32_t largest = 0;
    };
    const auto walk = [](uint32_t bank) {
        Bank total;
        const auto add = [&](uint32_t piece, uint32_t& sum) {
            const uint32_t size = load<uint32_t>(piece + kPieceSize);
            if (static_cast<int32_t>(size) > total.largest) total.largest = static_cast<int32_t>(size);
            sum += size;
        };
        for (uint32_t piece = load<uint32_t>(bank + kBankFreeList); piece != 0; piece = load<uint32_t>(piece + kPieceNext))
            add(piece, total.free);
        for (uint32_t piece = load<uint32_t>(bank); piece != 0; piece = load<uint32_t>(piece + kPieceNext))
            if ((load<uint16_t>(piece) & kPieceKept) == 0) add(piece, total.reclaimable);
        return total;
    };
    const Bank first = walk(kFirstBank), second = walk(kSecondBank);
    uint32_t emptyCells = 0;
    for (uint32_t block = load<uint32_t>(kBlockList); block != 0; block = load<uint32_t>(block + kBlockNext)) {
        const uint32_t kind = load<uint16_t>(block) >> 12;
        const CellKind cells = kind < 9 ? kCells[kind] : kCells[0];
        for (uint32_t cell = 0; cell < cells.count; ++cell)
            if (load<uint32_t>(block + kBlockCells + 4 * cell) == 0) emptyCells += cells.bytes;
    }
    store<uint32_t>(firstBank, first.free + first.reclaimable);
    store<uint32_t>(secondBank, second.free + second.reclaimable);
    store<uint32_t>(inBlocks, emptyCells);
    store<int32_t>(largest, first.largest >= second.largest ? first.largest : second.largest);
    return 0;
}

// kmGetFreeTextureMem @0C04D960(total, second): asks the texture bank list for four words; *total gets the first
// three added up and *second the fourth. Returns the list walk's result.
uint32_t km_get_free_texture_mem(uint32_t total, uint32_t second) {
    GuestFrame frame(28);   // pr, then 24 bytes: four output words and the two destination pointers
    store<uint32_t>(frame[20], total);
    store<uint32_t>(frame[16], second);
    const uint32_t result = call_game<uint32_t>(kFreeMemoryList, frame[0], frame[4], frame[8], frame[12]);
    const uint32_t sum = load<uint32_t>(frame[0]) + load<uint32_t>(frame[4]) + load<uint32_t>(frame[8]);
    store<uint32_t>(load<uint32_t>(frame[20]), sum);
    store<uint32_t>(load<uint32_t>(frame[16]), load<uint32_t>(frame[12]));
    return result;
}

// kmStopDisplayFrameBuffer @0C04A700: clears bit 0 of the frame buffer control register image and sets the display
// bit of the display control image (written to the registers), resets the TA and the PVR core, rewrites both
// registers, waits for the frame counter to change and sets the stop flag. Returns 0.
uint32_t km_stop_display_frame_buffer() {
    GuestFrame frame(8);   // r14 and pr
    const auto write_registers = [] {
        call_game<uint32_t>(kPvrWriteReg, kRegisterFramebuffer, load<uint32_t>(kFramebufferControl) & ~1u);
        call_game<uint32_t>(kPvrWriteReg, kRegisterDisplay, load<uint32_t>(kDisplayControl) | kDisplayBit);
    };
    write_registers();
    call_game<uint32_t>(kResetTaState);
    call_game<uint32_t>(kSoftResetTaCore);
    write_registers();
    const uint32_t counter = load<uint32_t>(kFrameCounter);
    while (load<uint32_t>(kFrameCounter) == counter) loop_back_edge(0x0C04A746);
    store<uint32_t>(kStopFlag, 1);
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C0515E0, kmStartVertexStrip, game::sdk::km_start_vertex_strip)
VS2_GAME_FUNCTION(0x0C051644, kmSetVertex, game::sdk::km_set_vertex)
VS2_GAME_FUNCTION(0x0C04D960, kmGetFreeTextureMem, game::sdk::km_get_free_texture_mem)
VS2_GAME_FUNCTION(0x0C04A700, kmStopDisplayFrameBuffer, game::sdk::km_stop_display_frame_buffer)
VS2_GAME_FUNCTION(0x0C055500, tex_get_free_memory_list, game::sdk::tex_free_memory_list)
