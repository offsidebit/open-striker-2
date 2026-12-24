// Small helpers of the boot code (the start-up shims copied into low memory, 8C004000..).
//
// They run from the uncached P2 mirror (AC00xxxx), so their bindings name that address: it is where their entry safe
// point resumes. Their callers are hand-written boot assembly, so they are bound at register level (abi.h) and leave
// every register as the originals do.
#include "abi.h"

namespace vs2::game::engine {
namespace {

// DMAC transfer-count registers DMATCR0..2 (channel registers are 0x10 apart).
constexpr uint32_t kDmaTransferCount0 = 0xFFA00008;
constexpr uint32_t kDmaChannelStride = 0x10;

// The board id word the boot code reads at start-up, and the id of a board without the LED port.
constexpr uint32_t kBoardId = 0xAC00F71C;
constexpr uint32_t kBoardWithoutLeds = 0x8F;
constexpr uint32_t kLedPort = 0xA30100A0;

// mem_copy_words_boot: copies r6 words from r5 to r4 (nothing for a count <= 0). Leaves r0 and r7 past the copied
// words, r3 the last word, r4 the count copied and T the result of the last loop test.
void copy_words(Sh4Ctx& cpu) {
    const int32_t count = static_cast<int32_t>(cpu.r[6]);
    uint32_t destination = cpu.r[4], source = cpu.r[5];
    int32_t copied = 0;
    cpu.t = count > 0;
    if (cpu.t) {
        for (;;) {
            cpu.r[3] = bus::load<uint32_t>(source);
            source += 4;
            ++copied;
            cpu.t = copied >= count;
            bus::store<uint32_t>(destination, cpu.r[3]);
            destination += 4;
            if (cpu.t) break;
            loop_back_edge(0xAC004900);
        }
    }
    cpu.r[0] = destination;
    cpu.r[7] = source;
    cpu.r[4] = static_cast<uint32_t>(copied);
}

// mem_fill_words_boot: stores the word r5 into r6 words from r4 (nothing for a count <= 0). Leaves r7 past the filled
// words, r4 the count stored and T the result of the last loop test.
void fill_words(Sh4Ctx& cpu) {
    const int32_t count = static_cast<int32_t>(cpu.r[6]);
    const uint32_t value = cpu.r[5];
    uint32_t destination = cpu.r[4];
    int32_t filled = 0;
    cpu.t = count > 0;
    if (cpu.t) {
        for (;;) {
            ++filled;
            bus::store<uint32_t>(destination, value);
            cpu.t = filled >= count;
            destination += 4;
            if (cpu.t) break;
            loop_back_edge(0xAC004918);
        }
    }
    cpu.r[7] = destination;
    cpu.r[4] = static_cast<uint32_t>(filled);
}

// sys_write_led_port: writes the inverted byte r4 to the LED port, unless the board has none. Leaves r1 the board id
// address, r2 the id, r3 the port (or the id it compared with) and T the comparison.
void write_led_port(Sh4Ctx& cpu) {
    cpu.r[1] = kBoardId;
    cpu.r[3] = kBoardWithoutLeds;
    cpu.r[2] = bus::load<uint32_t>(kBoardId);
    cpu.t = cpu.r[2] == kBoardWithoutLeds;
    if (cpu.t) return;
    cpu.r[3] = kLedPort;
    cpu.r[4] = ~cpu.r[4];
    bus::store<uint8_t>(kLedPort, static_cast<uint8_t>(cpu.r[4]));
}

// sys_clear_dmac_counts: zeroes the transfer counts of DMAC channels 0..2. Leaves the three register addresses in
// r3, r2, r1 and zero in r4.
void clear_dma_counts(Sh4Ctx& cpu) {
    cpu.r[4] = 0;
    cpu.r[3] = kDmaTransferCount0;
    bus::store<uint32_t>(cpu.r[3], 0);
    cpu.r[2] = kDmaTransferCount0 + kDmaChannelStride;
    bus::store<uint32_t>(cpu.r[2], 0);
    cpu.r[1] = kDmaTransferCount0 + 2 * kDmaChannelStride;
    bus::store<uint32_t>(cpu.r[1], 0);
}

// The exception entry's saved context: a pointer at 8C00FA1C to the current context block, and the event code
// (8C00FA18) the vector code recorded.
constexpr uint32_t kEventCode = 0x8C00FA18;
constexpr uint32_t kCurrentContext = 0x8C00FA1C;
constexpr uint32_t kContextEventSlot = 124;
constexpr uint32_t kTrapEvent = 0x160;             // TRAPA
constexpr uint32_t kNmiEvent = 0x1C0;              // non-maskable interrupt
constexpr uint32_t kTrapImmediate = 0xFF000020;    // TRA
constexpr uint32_t kExceptionEvent = 0xFF000024;   // EXPEVT
constexpr uint32_t kInterruptEvent = 0xFF000028;   // INTEVT
constexpr uint32_t kDmaOperation = 0xFFA00040;     // DMAOR
constexpr uint32_t kDmaNmiFlag = 0x2;              // DMAOR.NMIF

// sys_save_event_code: completes the event code the vector code recorded and stores it in the current context
// (slot +124): a TRAPA gets its immediate (TRA >> 2) in the upper half, an NMI clears the DMAC's NMI flag (DMAOR.NMIF), and
// a zero code is taken from EXPEVT. Then clears EXPEVT, INTEVT and TRA. Leaves r0 = 124, r2..r6 holding the last
// addresses and values it used, r1 = -3 after the DMAOR write, and T = "the code was zero".
void save_event_code(Sh4Ctx& cpu) {
    cpu.r[3] = kEventCode;
    cpu.r[2] = kTrapEvent;
    cpu.r[5] = kTrapImmediate;
    uint32_t code = bus::load<uint32_t>(kEventCode);
    cpu.t = code == kTrapEvent;
    if (cpu.t) {
        const int32_t immediate = static_cast<int32_t>(bus::load<uint32_t>(kTrapImmediate)) >> 2;
        cpu.r[0] = static_cast<uint32_t>(immediate) << 16;
        code |= cpu.r[0];
    }
    cpu.r[3] = kNmiEvent;
    cpu.t = code == kNmiEvent;
    if (cpu.t) {
        cpu.r[2] = kDmaOperation;
        cpu.r[1] = ~kDmaNmiFlag;
        cpu.r[0] = bus::load<uint32_t>(kDmaOperation) & cpu.r[1];
        bus::store<uint32_t>(kDmaOperation, cpu.r[0]);
    }
    cpu.r[6] = kExceptionEvent;
    cpu.t = code == 0;
    if (cpu.t) code = bus::load<uint32_t>(kExceptionEvent);
    cpu.r[3] = kCurrentContext;
    cpu.r[0] = kContextEventSlot;
    cpu.r[2] = bus::load<uint32_t>(kCurrentContext);
    bus::store<uint32_t>(cpu.r[2] + kContextEventSlot, code);
    cpu.r[4] = 0;
    bus::store<uint32_t>(kExceptionEvent, 0);
    cpu.r[2] = kInterruptEvent;
    bus::store<uint32_t>(kInterruptEvent, 0);
    bus::store<uint32_t>(kTrapImmediate, 0);
}

// SH-4 serial port with FIFO (SCIF).
constexpr uint32_t kScifMode = 0xFFE80000;  // SCSMR2
constexpr uint32_t kScifBitRate = 0xFFE80004;  // SCBRR2
constexpr uint32_t kScifControl = 0xFFE80008;  // SCSCR2
constexpr uint32_t kScifFifoControl = 0xFFE80018;  // SCFCR2
constexpr uint16_t kScifFifoReset = 0x06;  // SCFCR2: TFRST | RFRST
constexpr uint16_t kScifTransmitReceive = 0x30;  // SCSCR2: TE | RE
constexpr uint8_t kBitRate115200 = 13;  // SCBRR2 values for the bus clock
constexpr uint8_t kBitRate38400 = 40;
constexpr int32_t kSettleIterations = 100000;

// sys_scif_init: resets the serial port and sets its bit rate for the baud rate in r5 (115200 or 38400; the codes 115
// and 384 mean the same; any other rate keeps the current SCBRR2), waits a fixed delay counted in a stack word, then
// enables transmit and receive. Leaves r0 = 0, r1 = SCFCR2, r2 and r4 the delay count, r3 = 0x30, r6 = 0,
// r7 = SCSCR2 and T set (the delay loop's last test).
void init_serial_port(Sh4Ctx& cpu) {
    const uint32_t baud = cpu.r[5];
    const uint32_t counter = cpu.r[15] - 4;  // the original's only local
    bus::store<uint16_t>(kScifControl, 0);
    bus::store<uint16_t>(kScifFifoControl, kScifFifoReset);
    bus::store<uint16_t>(kScifMode, 0);
    if (baud == 115 || baud == 115200) {
        bus::store<uint8_t>(kScifBitRate, kBitRate115200);
    } else if (baud == 384 || baud == 38400) {
        bus::store<uint8_t>(kScifBitRate, kBitRate38400);
    }

    int32_t count = 0;
    bus::store<uint32_t>(counter, 0);
    while (count < kSettleIterations) {
        loop_back_edge(0xAC0059D0);
        ++count;
    }
    bus::store<uint32_t>(counter, static_cast<uint32_t>(count));
    bus::store<uint16_t>(kScifFifoControl, 0);
    bus::store<uint16_t>(kScifControl, kScifTransmitReceive);

    cpu.r[0] = 0;
    cpu.r[1] = kScifFifoControl;
    cpu.r[2] = static_cast<uint32_t>(count);
    cpu.r[3] = kScifTransmitReceive;
    cpu.r[4] = static_cast<uint32_t>(kSettleIterations);
    cpu.r[6] = 0;
    cpu.r[7] = kScifControl;
    cpu.t = 1;
}

}  // namespace
}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0xAC0048F6, mem_copy_words_boot, game::engine::copy_words)
VS2_GAME_FUNCTION(0xAC004910, mem_fill_words_boot, game::engine::fill_words)
VS2_GAME_FUNCTION(0xAC004926, sys_write_led_port, game::engine::write_led_port)
VS2_GAME_FUNCTION(0xAC004988, sys_clear_dmac_counts, game::engine::clear_dma_counts)
VS2_GAME_FUNCTION(0xAC004268, sys_save_event_code, game::engine::save_event_code)
VS2_GAME_FUNCTION(0xAC005990, sys_scif_init, game::engine::init_serial_port)
