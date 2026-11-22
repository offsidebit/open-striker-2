// Maple driver set-up: interrupt sources and state tables.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kEnableIrqSource = 0x0C0222D0;  // (source, handler, priority, argument) -> handle
constexpr uint32_t kMemSet = 0x0C03CE68;           // (destination, value, count)
constexpr uint32_t kTouchRequestEntry = 0x0C031102;
constexpr uint32_t kResetPortRecord = 0x0C031EC4;  // (port record)
constexpr uint32_t kContextInit = 0x0C030B9C;      // (a, b)

// Interrupt sources: four {source, handler, priority word} entries; the
// handles returned by the enable call are stored in the handle table.
constexpr uint32_t kSourceVblank = 2304;
constexpr uint32_t kSourceDma = 2560;
constexpr uint32_t kSourceAsic = 2592;
constexpr uint32_t kHandlerVblankService = 0x0C0308BC;
constexpr uint32_t kHandlerRunCallbacks = 0x0C0308FE;
constexpr uint32_t kHandlerAckAsic = 0x0C030A1C;
constexpr uint32_t kHandlerAsicSecond = 0x0C030A24;
constexpr uint32_t kPriorityWords = 0x0C12A570;    // one word per source
constexpr uint32_t kHandleTable = 0x0C1B19C8;      // one word per source

// State words cleared (value 0 unless stated).
constexpr uint32_t kStateWords[] = {0x0C1B1CD0, 0x0C1B1F1C, 0x0C1B1F24, 0x0C1B1F28, 0x0C1B1F2C,
                                    0x0C1B1F34, 0x0C1B1F48, 0x0C1B1F4C, 0x0C1B1F50};
constexpr uint32_t kStateWordMinusOne = 0x0C1B1F30;  // set to -1
struct ClearedBlock {
    uint32_t address;
    uint32_t size;
};
constexpr ClearedBlock kClearedBlocks[] = {{0x0C1B1C98, 56}, {0x0C1B1A58, 576}, {0x0C1B1CD8, 576}, {0x0C1B19D8, 128}};

// Port tables.
constexpr uint32_t kContextWord = 0x0C1B24EC;      // word: first argument of the table reset
constexpr uint32_t kFlagA = 0x0C1B1FA4;
constexpr uint32_t kFlagB = 0x0C1B1FA0;
constexpr uint32_t kFlagC = 0x0C1B1FA8;
constexpr uint32_t kPortRecords = 0x0C1B1FAC;      // 24 records of 52 bytes
constexpr uint32_t kPortRecordStride = 52;
constexpr uint32_t kPortRecordsSize = 1248;
constexpr uint32_t kPortCount = 24;
constexpr uint32_t kPortRecordRequestWord = 48;
constexpr uint32_t kPortWordTable = 0x0C1B248C;    // one word per port
constexpr uint32_t kPortByteTableA = 0x0C1B24F2;   // one byte per port
constexpr uint32_t kPortByteTableB = 0x0C1B250A;   // one byte per port
constexpr uint32_t kSingleByteA = 0x0C1B24F0;
constexpr uint32_t kSingleByteB = 0x0C1B24F1;
constexpr uint8_t kSingleByteAValue = 192;
constexpr uint8_t kSingleByteBValue = 160;

}  // namespace

// Registers the four interrupt handlers and clears the driver's state words
// and tables.
void init_state() {
    GuestFrame frame(16);
    struct Source {
        uint32_t source;
        uint32_t handler;
    };
    const Source sources[] = {{kSourceVblank, kHandlerVblankService},
                              {kSourceDma, kHandlerRunCallbacks},
                              {kSourceDma, kHandlerAckAsic},
                              {kSourceAsic, kHandlerAsicSecond}};
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t handle = call_game<uint32_t>(kEnableIrqSource, sources[i].source, sources[i].handler,
                                                    load<uint32_t>(kPriorityWords + 4 * i), 0u);
        store<uint32_t>(kHandleTable + 4 * i, handle);
    }
    for (const uint32_t address : kStateWords) store<uint32_t>(address, 0);
    store<uint32_t>(kStateWordMinusOne, 0xFFFFFFFF);
    for (const ClearedBlock& block : kClearedBlocks) call_game<uint32_t>(kMemSet, block.address, 0u, block.size);
}

// Resets the port tables for a new context: stores the first argument,
// clears the 24 port records (re-initialising each) and the per-port tables.
// When both context arguments are given the context init is run too.
void reset_tables(uint32_t context, uint32_t second, uint32_t third) {
    GuestFrame frame(40);
    store<uint32_t>(kContextWord, context);
    store<uint32_t>(kFlagA, 0);
    store<uint32_t>(kFlagB, 1);
    store<uint32_t>(kFlagC, 0);
    call_game<uint32_t>(kMemSet, kPortRecords, 0u, kPortRecordsSize);
    if (third != 0 && second != 0) {
        store<uint32_t>(kFlagA, 1);
        call_game<uint32_t>(kContextInit, second, third);
    }
    for (uint32_t port = 0; port < kPortCount; ++port) {
        const int16_t offset = static_cast<int16_t>(multiply_s16(port, kPortRecordStride));
        const uint32_t record = kPortRecords + static_cast<uint32_t>(static_cast<int32_t>(offset));
        store<uint32_t>(record + kPortRecordRequestWord, call_game<uint32_t>(kTouchRequestEntry, port));
        call_game<void>(kResetPortRecord, record);
        store<uint32_t>(kPortWordTable + 4 * port, 0);
        store<uint8_t>(kPortByteTableA + port, 0);
        store<uint8_t>(kPortByteTableB + port, 0);
    }
    store<uint8_t>(kSingleByteA, kSingleByteAValue);
    store<uint8_t>(kSingleByteB, kSingleByteBValue);
}

// Starts the driver with all interrupts masked: resets its state tables, sets up its context with the two DMA
// buffers (maple_init_context(send, 0xC000, receive)), takes the first snapshot of the ports and marks the driver
// started (0C1B1F18 = 1). Restores the interrupt level and returns maple_init_context's result.
uint32_t maple_set_context_init(uint32_t receive_buffer, uint32_t send_buffer) {
    constexpr uint32_t kInitState = 0x0C030A88;      // maple_init_state()
    constexpr uint32_t kInitContext = 0x0C03D070;    // maple_init_context(send buffer, -, receive buffer)
    constexpr uint32_t kSnapshotPorts = 0x0C030A46;  // maple_snapshot_ports()
    constexpr uint32_t kDriverStarted = 0x0C1B1F18;
    constexpr uint32_t kUnusedSize = 0xC000;         // set in the second argument register, never read
    constexpr uint32_t kImaskShift = 4, kImaskBits = 0xF0;
    GuestFrame frame(16);   // return address and three locals
    const uint32_t savedLevel = (get_sr(&g_cpu) >> kImaskShift) & 15;
    set_sr(&g_cpu, get_sr(&g_cpu) | kImaskBits);
    call_game(kInitState);
    const uint32_t result = call_game<uint32_t>(kInitContext, send_buffer, kUnusedSize, receive_buffer);
    call_game(kSnapshotPorts);
    store<uint32_t>(kDriverStarted, 1);
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kImaskBits) | savedLevel << kImaskShift);
    return result;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C030A88, maple_init_state, game::input::init_state)
VS2_GAME_FUNCTION(0x0C031D40, maple_reset_tables, game::input::reset_tables)
VS2_GAME_FUNCTION(0x0C030B9C, maple_set_context_init, game::input::maple_set_context_init)
