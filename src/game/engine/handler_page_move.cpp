// Moving the 256-byte page that holds the exception handler reached through the vector word at VBR + 0x19C.
//
// sys_icache_invalidate runs 0C05216C with the page's new address after invalidating the instruction cache. Three
// words keep the state: 0C18ADB0 the current page address (0 before the first move), 0C18ADB8 the page the handler
// was first found in (the handler's address rounded up to 256 bytes) and 0C18ADAC the handler's address. The routine
// blocks exceptions (SR.BL) meanwhile; the operand-cache purges (ocbp) of both pages are no-ops on this port, but
// their loops keep the original's back-edge safe points.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kHandlerAddress = 0x0C18ADAC;
constexpr uint32_t kCurrentPage = 0x0C18ADB0;
constexpr uint32_t kFirstPage = 0x0C18ADB8;
constexpr uint32_t kBlockExceptions = 0x10000000;   // SR.BL
constexpr uint32_t kVectorOffset = 412;             // the handler's vector word, VBR + 0x19C
constexpr uint32_t kUncachedMirror = 0xA0000000;    // P2
constexpr uint32_t kPageBytes = 256;
constexpr uint32_t kPageMask = 0xFFFFFF00;

// The original's ocbp loop over a page's 32-byte lines, line count (256 / 32) + 1: only its back edges remain.
void purge_page_lines(uint32_t loopHead) {
    constexpr uint32_t kLineCount = (kPageBytes >> 5) + 1;
    for (uint32_t remaining = kLineCount; --remaining != 0;) loop_back_edge(loopHead);
}

}  // namespace

// engine_icache_irq_guard_enter: moves the handler page to `page` (with `page` = 0, to the page recorded first; with
// nothing recorded either, it does nothing). On the first move the old page is the handler's own address rounded up
// to 256 bytes, which is recorded. The handler address is shifted by the move; the words are copied from 256 bytes
// below the old page to 256 bytes below the new one (only when they differ) and the vector word is pointed at the
// new handler address, through the uncached mirror. SR is restored at the end.
void move_handler_page(uint32_t page) {
    constexpr uint32_t kCopyWords = 64;
    GuestFrame frame(16);   // saved r14, r13, r12 and SR
    const uint32_t savedSr = get_sr(&g_cpu);
    store<uint32_t>(frame[0], savedSr);
    set_sr(&g_cpu, savedSr | kBlockExceptions);
    const uint32_t current = load<uint32_t>(kCurrentPage);
    if (page == 0) {
        if (current == 0) {
            set_sr(&g_cpu, load<uint32_t>(frame[0]));
            return;
        }
        page = load<uint32_t>(kFirstPage);
    }
    uint32_t handler, oldPage;
    if (current == 0) {
        handler = load<uint32_t>(((g_cpu.vbr | kUncachedMirror) + kVectorOffset));
        oldPage = (handler + (kPageBytes - 1)) & kPageMask;
        store<uint32_t>(kFirstPage, oldPage);
    } else {
        handler = load<uint32_t>(kHandlerAddress);
        oldPage = current;
    }
    const uint32_t source = oldPage + kPageMask;      // oldPage - 256
    store<uint32_t>(kHandlerAddress, handler + page - oldPage);
    const uint32_t destination = page + kPageMask;    // page - 256
    store<uint32_t>(kCurrentPage, page);
    purge_page_lines(0x0C0521F8);
    purge_page_lines(0x0C052212);
    if (source != destination) {
        for (uint32_t i = 0; i < kCopyWords; ++i) {
            loop_back_edge(0x0C052228);
            store<uint32_t>(destination + 4 * i, load<uint32_t>(source + 4 * i));
        }
        store<uint32_t>((g_cpu.vbr + kVectorOffset) | kUncachedMirror, load<uint32_t>(kHandlerAddress));
    }
    set_sr(&g_cpu, load<uint32_t>(frame[0]));
}

// engine_irq_restore_sr_tail: the end of the routine above - restores SR from @r15 and returns through its frame
// (SR, then r12, r13, r14). Bound at register level.
void restore_sr_and_return(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[3] = load<uint32_t>(r[15]);
    set_sr(&cpu, r[3]);
    r[15] += 4;
    for (const int reg : {12, 13, 14}) {
        r[reg] = load<uint32_t>(r[15]);
        r[15] += 4;
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C05216C, engine_icache_irq_guard_enter, game::engine::move_handler_page)
VS2_GAME_FUNCTION(0x0C052240, engine_irq_restore_sr_tail, game::engine::restore_sr_and_return)
