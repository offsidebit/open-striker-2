// Flushing a selection of the five tile-accelerator lists of the list bank at 0C1BAF20 through the store queue.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {

namespace {

// The dummy sprite of a list's closing blocks: the header's words at `header`, the sprite vertex's at `vertex`.
TaSprite dummy_sprite(uint32_t header, uint32_t vertex) {
    TaSprite sprite;
    sprite.control = load<uint32_t>(header);
    sprite.isp = load<uint32_t>(header + 4);
    sprite.tsp = load<uint32_t>(header + 8);
    sprite.texture = load<uint32_t>(header + 12);
    sprite.baseColour = load<uint32_t>(header + 16);
    sprite.offsetColour = load<uint32_t>(header + 20);
    for (int corner = 0; corner < 4; ++corner) {
        sprite.x[corner] = load<float>(vertex + 4 + 12 * corner);
        sprite.y[corner] = load<float>(vertex + 8 + 12 * corner);
        if (corner < 3) sprite.depth[corner] = load<float>(vertex + 12 + 12 * corner);
    }
    for (int corner = 0; corner < 3; ++corner) sprite.uv[corner] = load<uint32_t>(vertex + 52 + 4 * corner);
    return sprite;
}

}  // namespace

// ta_list_flush_via_sq: closes list `list` of the list bank (`bank` +0: pointer to the lists' write pointers,
// +4: pointer to the word whose list bits 0x00830000 go into the closing header). Unless the list holds exactly
// eight words, a 32-byte closing header (word 0: those bits plus 0xA0000000 for even lists, 0x81000040 for odd
// ones - the modifier-volume lists; the rest from the template at 0C18AD4C) and two 64-byte blocks from 0C18AD6C
// are written to the list's position. Then a user tile clip parameter (0x20000000) with the clip rectangle
// (first..fourth; the third and fourth are stack arguments) closes it. Every block goes through the store queues:
// QACR0/1 get the target's top byte, the block is copied to the queue area with sq_copy_vertex_block and each
// 32 bytes are sent with `pref`, and the list's write pointer advances by the block size. Returns 0.
int32_t ta_list_flush_via_sq(uint32_t bank, int32_t list, uint32_t first, uint32_t second) {
    constexpr uint32_t kListRemainingWords = 0x0C050472, kCopyBlock = 0x0C058A20;
    constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;
    constexpr uint32_t kQueueAddressMask = 0x03FFFFFF, kStoreQueueArea = 0xE0000000;
    constexpr uint32_t kHeaderTemplate = 0x0C18AD4C, kPaddingBlock = 0x0C18AD6C;
    constexpr uint32_t kHeaderListBits = 0x00830000;
    constexpr uint32_t kEvenListHeader = 0xA0000000, kOddListHeader = 0x81000040;
    constexpr uint32_t kUserTileClip = 0x20000000;
    constexpr int32_t kEmptyListWords = 8;
    constexpr int kPaddingBlocks = 2;
    constexpr uint32_t kHeaderBytes = 32, kPaddingBytes = 64, kQueueBytes = 32;
    constexpr uint32_t kFrameBytes = 76;     // r8-r14, pr and 44 bytes of locals
    constexpr uint32_t kClipParameter = 12;  // local 32-byte block; words 1-3 are left as they are on the stack
    const uint32_t third = stack_argument<uint32_t>(0), fourth = stack_argument<uint32_t>(1);
    const uint32_t slot = static_cast<uint32_t>(list) << 2;
    GuestFrame frame(kFrameBytes);

    // With native submission the blocks are handed over as values: `submit(destination)` gets where the block
    // lands (the TA FIFO or a list in RAM). The queue is still filled, so it holds what the original leaves there.
    using Submit = void (*)(uint32_t destination, bool fifo, uint32_t source);
    const bool native = ta_native_enabled();
    // Sends `bytes` from `source` to the list's current position and advances its write pointer.
    auto send = [&](uint32_t source, uint32_t bytes, Submit submit) {
        const uint32_t target = load<uint32_t>(load<uint32_t>(bank) + slot);
        const uint32_t areaBits = target >> 16 >> 8;
        store<uint32_t>(kQueueAreaControl0, areaBits);
        store<uint32_t>(kQueueAreaControl1, areaBits);
        const uint32_t queue = (target & kQueueAddressMask) | kStoreQueueArea;
        call_game(kCopyBlock, queue, source, bytes);
        const uint32_t destination = ta_queue_destination(queue);
        const bool fifo = ta_fifo_destination(destination);
        if (native && (fifo || ta_ram_destination(destination)))
            submit(destination, fifo, source);
        else
            for (uint32_t offset = 0; offset < bytes; offset += kQueueBytes) mem_pref(queue + offset);
        const uint32_t pointer = load<uint32_t>(bank) + slot;
        store<uint32_t>(pointer, load<uint32_t>(pointer) + bytes);
    };

    if (call_game<int32_t>(kListRemainingWords, list) != kEmptyListWords) {
        const uint32_t listBits = load<uint32_t>(load<uint32_t>(bank + 4)) & kHeaderListBits;
        store<uint32_t>(kHeaderTemplate, listBits | ((list & 1) ? kOddListHeader : kEvenListHeader));
        if ((list & 1) == 0) {
            // Even lists: a sprite header, and two sprite vertices far off screen (a dummy sprite drawn twice).
            send(kHeaderTemplate, kHeaderBytes, [](uint32_t, bool, uint32_t) {});
            for (int i = 0; i < kPaddingBlocks; ++i) {
                const bool opening = i == 0;
                send(kPaddingBlock, kPaddingBytes, opening ? Submit([](uint32_t destination, bool fifo, uint32_t vertex) {
                    const TaSprite sprite = dummy_sprite(kHeaderTemplate, vertex);
                    if (fifo)
                        ta_native_sprite_direct(sprite);
                    else
                        ta_native_run_sprite(destination - kHeaderBytes, sprite);
                }) : Submit([](uint32_t destination, bool fifo, uint32_t vertex) {
                    const TaSprite sprite = dummy_sprite(kHeaderTemplate, vertex);
                    if (fifo)
                        ta_native_sprite_vertex_direct(sprite);
                    else
                        ta_native_run_sprite_vertex(destination, sprite);
                }));
            }
        } else {
            // Odd lists (modifier volumes): a volume header and two triangles from the same words.
            send(kHeaderTemplate, kHeaderBytes, [](uint32_t destination, bool fifo, uint32_t source) {
                const TaHeader header{load<uint32_t>(source), load<uint32_t>(source + 4), load<uint32_t>(source + 8),
                                      load<uint32_t>(source + 12), false, {}};
                if (fifo)
                    ta_native_header_direct(header);
                else
                    ta_native_run_header(destination, header);
            });
            for (int i = 0; i < kPaddingBlocks; ++i)
                send(kPaddingBlock, kPaddingBytes, [](uint32_t destination, bool fifo, uint32_t source) {
                    TaTriangle triangle;
                    for (int k = 0; k < 9; ++k) triangle.corner[k / 3][k % 3] = load<float>(source + 4 + 4 * k);
                    if (fifo)
                        ta_native_triangle_direct(triangle);
                    else
                        ta_native_run_triangle(destination, triangle);
                });
        }
    }
    const uint32_t clip = frame[kClipParameter];
    store<uint32_t>(clip + 0, kUserTileClip);
    store<uint32_t>(clip + 16, first);
    store<uint32_t>(clip + 20, second);
    store<uint32_t>(clip + 24, third);
    store<uint32_t>(clip + 28, fourth);
    send(clip, kQueueBytes, [](uint32_t destination, bool fifo, uint32_t) {
        if (fifo)
            ta_native_user_clip_direct();
        else
            ta_native_run_user_clip(destination);
    });
    return 0;
}

// ta_flush_lists_by_mask: for each set bit i (0..4) of the stack argument `mask`, flushes list i of the bank
// with ta_list_flush_via_sq(bank, i, first, second, [stack] third, fourth).
void ta_flush_lists_by_mask(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) {
    constexpr uint32_t kFlushList = 0x0C0516AA;   // ta_list_flush_via_sq
    constexpr uint32_t kListBank = 0x0C1BAF20;
    constexpr uint32_t kLists = 5;
    int32_t mask = stack_argument<int32_t>(0);
    GuestFrame frame(40);   // five saved registers, pr and the copies of the four register arguments
    for (uint32_t list = 0; list < kLists; ++list, mask >>= 1) {
        if ((mask & 1) == 0) continue;
        PushedWords stackArguments{fourth, third};
        call_game(kFlushList, kListBank, list, first, second);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0516AA, ta_list_flush_via_sq, game::gfx::ta_list_flush_via_sq)
VS2_GAME_FUNCTION(0x0C0260D0, ta_flush_lists_by_mask, game::gfx::ta_flush_lists_by_mask)
