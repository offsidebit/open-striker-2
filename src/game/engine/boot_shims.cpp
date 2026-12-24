// The system start-up (Katana's boot shims): 1ST_READ.BIN's entry copies them to 8C004000, and they set up the
// exception vectors and register contexts, probe the boards' serial port and LEDs, and switch to the game.
//
// The shims are position-independent hand-written code running from the uncached P2 mirror (AC00xxxx): they reach
// each other through addresses computed from their own location (mova), and their bindings name that mirror. The
// boot code saves all of its registers into the boot context when it starts the game, so every function here is
// bound at register level and leaves every register as the original does; calls are `jsr` with the original's
// return address in pr (jump_to_subroutine).
#include "abi.h"

namespace vs2::game::engine {
namespace {

// Shim entry points, as the shims compute them.
constexpr uint32_t kResetEntry = 0xAC004000;          // boot_shim_reset_entry
constexpr uint32_t kCopyWords = 0xAC0048F6;           // mem_copy_words_boot(destination, source, words)
constexpr uint32_t kFillWords = 0xAC004910;           // mem_fill_words_boot(destination, value, words)
constexpr uint32_t kWriteLedPort = 0xAC004926;        // sys_write_led_port(pattern)
constexpr uint32_t kSwitchToEntry = 0xAC00493A;       // boot_shim_switch_to_entry
constexpr uint32_t kClearDmaCounts = 0xAC004988;      // sys_clear_dmac_counts
constexpr uint32_t kInitHandlerTables = 0xAC004998;   // sys_init_handler_tables
constexpr uint32_t kInitContextSlots = 0xAC004B18;    // boot_shim_init_context_slots
constexpr uint32_t kSaveEventCode = 0xAC004268;       // sys_save_event_code
constexpr uint32_t kHeartbeat = 0xAC0044D4;           // boot_shim_bounce_bit_tick
constexpr uint32_t kProbeDevices = 0xAC004530;        // boot_shim_probe_devices
constexpr uint32_t kProbeDispatch = 0xAC00479A;       // boot_shim_probe_dispatch
constexpr uint32_t kSerialInit = 0xAC005990;          // sys_scif_init(port, baud)
// Debug-monitor routines of the development boards; never reached on a retail console.
constexpr uint32_t kBoardProbe = 0xAC004E3C;
constexpr uint32_t kMonitorPoll0 = 0xAC00502A;
constexpr uint32_t kMonitorPoll1 = 0xAC005880;
constexpr uint32_t kMonitorRead = 0xAC0042AA;
constexpr uint32_t kMonitorHandle = 0xAC004302;
constexpr uint32_t kMonitorBefore = 0xAC004FE6;
constexpr uint32_t kMonitorAfter = 0xAC004F88;

constexpr uint32_t kP2 = 0xA0000000;                  // the uncached mirror bit the shims OR into addresses

// Boot state words.
constexpr uint32_t kMonitorTable0 = 0xAC00F700;
constexpr uint32_t kMonitorTable1 = 0xAC00F704;
constexpr uint32_t kSerialPresent0 = 0xAC00F708;      // set when the board probe answered
constexpr uint32_t kSerialPresent1 = 0xAC00F70C;      // set when the serial port initialised
constexpr uint32_t kLedPattern = 0xAC00F710;          // byte: the lit LED (a bouncing bit)
constexpr uint32_t kGameStarted = 0xAC00F714;
constexpr uint32_t kBootStage = 0xAC00F718;
constexpr uint32_t kBoardId = 0xAC00F71C;
constexpr uint32_t kHeartbeatCounter = 0xAC00F720;
constexpr uint32_t kLedDirection = 0xAC00F724;        // 0: towards the high bit
constexpr uint32_t kSystemId = 0x8C000070;            // halfword: '00' on the retail system
constexpr uint32_t kBoardIdPort = 0xA30100C0;         // byte: the development board's id
constexpr uint32_t kRetailSystemId = 12336;
constexpr uint32_t kRetailBoardId = 143;               // 0x8F: no LED port, no monitor

// Memory map of the system area.
constexpr uint32_t kVectorBase = 0x8C00F400;
constexpr uint32_t kVectorBaseCached = 0x0C00F400;
constexpr uint32_t kGeneralVector = 0x8C00F500;       // VBR + 0x100
constexpr uint32_t kTlbVector = 0x8C00F800;           // VBR + 0x400
constexpr uint32_t kInterruptVector = 0x8C00FA00;     // VBR + 0x600
constexpr uint32_t kVectorEntryWord = 0x14;           // the literal of a vector stub: where it jumps
constexpr uint32_t kHandlerTable = 0x8C00F5C0;
constexpr uint32_t kHandlerCount = 66;
constexpr uint32_t kDefaultHandler = 0xAC004054;
constexpr uint32_t kSystemAreaWords = 448;            // 8C00F400..8C00FB00
constexpr uint32_t kProgramStart = 0x0C010000;        // the shims' copy in 1ST_READ.BIN: cleared once copied
constexpr uint32_t kProgramStartWords = 4096;
constexpr uint32_t kReturnRoutine = 0x8C00FA20;       // sys_event_return_with_saved_registers
constexpr uint32_t kReturnRoutineSource = 0xAC004C20;
constexpr uint32_t kReturnRoutineWords = 8;
constexpr uint32_t kReturnRoutineLiteral = 0x8C00FA2C;
constexpr uint32_t kSavedWords = 0x8C00FA30;
constexpr uint32_t kSavedWordsEnd = 0x8C00FA3C;
constexpr uint32_t kReturnRoutineAddress = 0xAC004E04;  // words of the event entry, filled in here
constexpr uint32_t kSavedWordsEndAddress = 0xAC004E08;
constexpr uint32_t kVectorStubSource = 0xAC004C40;
constexpr uint32_t kVectorStubWords = 8;
constexpr uint32_t kExceptionEntry = 0xAC004C60;      // general exceptions and TLB misses (EXPEVT)
constexpr uint32_t kInterruptEntry = 0xAC004C66;      // interrupts (INTEVT)
constexpr uint32_t kCachedMask = 0x8FFFFFFF;
constexpr uint32_t kEventCode = 0x8C00FA18;
constexpr uint32_t kCurrentContext = 0x8C00FA1C;
constexpr uint32_t kTrapContext = 0x8C00F520;

// Register contexts: 8 slots of 0x200 bytes.
constexpr uint32_t kContextSlots = 0x8C00E000;
constexpr uint32_t kContextSlotBytes = 512;
constexpr uint32_t kContextSlotCount = 8;
constexpr uint32_t kSlotWords = 66;
constexpr uint32_t kSlotStackPointer = 60;
constexpr uint32_t kSlotVbr = 112;
constexpr uint32_t kSlotSsr = 116;
constexpr uint32_t kSlotSpc = 120;
constexpr uint32_t kSlotFpscr = 196;
constexpr uint32_t kSlotTaskWord = 288;
constexpr uint32_t kInitialSsr = 0x600000E0;          // privileged, bank 1, interrupts masked
constexpr uint32_t kInitialFpscr = 0x00040001;
constexpr uint32_t kTaskWordBase = 0x7001AFFE;
constexpr uint32_t kTaskWordStep = 0x01000000;

// Hardware.
constexpr uint32_t kCacheControl = 0xFF00001C;        // CCR
constexpr uint32_t kMmuControl = 0xFF000010;          // MMUCR
constexpr uint32_t kBootStack = 0xAC00FC00;
constexpr uint32_t kResetCacheControl = 2056;
constexpr uint32_t kHeartbeatPeriodMask = 4095;
constexpr uint32_t kLedDelay = 0x00020000;
constexpr uint32_t kLedBlinks = 3;
constexpr uint32_t kAllLeds = 255;
constexpr uint32_t kSerialBaudRate = 0x0001C200;      // 115200

// `dt rN; bf` delay loop: counts `count` down to zero with a safe point on every back-edge.
void delay_loop(Sh4Ctx& cpu, int reg, uint32_t count, uint32_t loopHead) {
    cpu.r[reg] = count;
    for (;;) {
        cpu.r[reg] -= 1;
        cpu.t = cpu.r[reg] == 0;
        if (cpu.t) break;
        loop_back_edge(loopHead);
    }
}

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], value);
}

uint32_t pop(Sh4Ctx& cpu) {
    const uint32_t value = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    return value;
}

}  // namespace

// boot_entry (1ST_READ.BIN's first instruction): copies the shims from AC010100..AC014000 to AC004000 and jumps to
// the reset entry, which never returns.
NeverReturns relocate_boot_shims(Sh4Ctx& cpu) {
    cpu.r[0] = 0xAC010100;
    cpu.r[1] = 0xAC014000;
    cpu.r[2] = kResetEntry;
    for (;;) {
        cpu.r[3] = bus::load<uint32_t>(cpu.r[0]);
        bus::store<uint32_t>(cpu.r[2], cpu.r[3]);
        cpu.r[0] += 4;
        cpu.r[2] += 4;
        cpu.t = cpu.r[1] == cpu.r[0];
        if (cpu.t) break;
        loop_back_edge(0xAC010006);
    }
    cpu.r[0] = kResetEntry;
    for (jump_game(cpu.r[0]);;) jump_game(cpu.pc);
}

// boot_shim_reset_entry: resets the caches and the MMU, installs the vectors and the register contexts, probes the
// board, blinks the LEDs, and then polls the debug monitor until it starts the game (boot_shim_switch_to_entry,
// which never returns). On a retail system the first pass starts the game.
NeverReturns reset_entry(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = kResetCacheControl;
    r[1] = kCacheControl;
    bus::store<uint32_t>(kCacheControl, kResetCacheControl);
    r[0] = 0;
    r[1] = kMmuControl;
    bus::store<uint32_t>(kMmuControl, 0);
    r[15] = kBootStack;
    r[0] = kVectorBase;
    cpu.vbr = kVectorBase;
    r[1] = 0xEFFFFFFF;  // clears SR.BL in the SR the shims return with
    r[0] = get_sr(&cpu) & r[1];
    cpu.ssr = r[0];
    r[1] = 0x00100000;  // FPSCR.SZ: pair moves
    r[0] = cpu.fpscr | r[1];
    set_fpscr(&cpu, r[0]);
    // jmp to the same code in the uncached mirror (AC004070).
    r[2] = 0xAC004070;
    r[0] = 0xAC004028;
    r[3] = kP2;
    r[1] = 0xAC004070;

    r[15] -= 20;
    r[14] = kP2;
    r[3] = kClearDmaCounts;
    r[0] = 0xAC004078;
    r[2] = kClearDmaCounts;
    jump_to_subroutine(kClearDmaCounts, 0xAC004082);
    r[0] = 0xAC004088;
    r[3] = kInitHandlerTables;
    r[2] = kInitHandlerTables;
    jump_to_subroutine(kInitHandlerTables, 0xAC004090);
    r[0] = 0xAC004094;
    r[3] = kInitContextSlots;
    r[2] = kInitContextSlots;
    jump_to_subroutine(kInitContextSlots, 0xAC00409E);

    r[1] = kBootStage;
    r[3] = 2;
    bus::store<uint32_t>(kBootStage, 2);
    r[4] = kBoardId;
    r[2] = kSystemId;
    r[3] = static_cast<uint32_t>(bus::load<int16_t>(kSystemId));
    r[0] = kRetailSystemId;
    cpu.t = r[3] == r[0];
    if (cpu.t) {
        r[1] = kRetailBoardId;
        bus::store<uint32_t>(kBoardId, r[1]);
    } else {
        r[1] = kBoardIdPort;
        r[3] = bus::load<uint8_t>(kBoardIdPort);
        bus::store<uint32_t>(kBoardId, r[3]);
    }
    r[2] = 0xAC004000;
    r[0] = 0xAC0040C4;
    r[3] = 6832;
    r[1] = 0xAC005AB0;
    r[2] = kMonitorTable0;
    r[0] = 0xAC0040D4;
    bus::store<uint32_t>(kMonitorTable0, r[1]);
    r[3] = 0xAC004000;
    r[0] = 6904;
    r[10] = 0;
    r[2] = kMonitorTable1;
    r[9] = kLedBlinks;
    r[3] = 0xAC005AF8;
    bus::store<uint32_t>(kMonitorTable1, r[3]);
    r[12] = kLedDelay;
    r[13] = kAllLeds;
    // Blink all LEDs three times.
    for (r[11] = r[10];;) {
        cpu.t = static_cast<int32_t>(r[11]) >= static_cast<int32_t>(r[9]);
        if (cpu.t) break;
        loop_back_edge(0xAC004138);
        r[3] = kWriteLedPort;
        r[0] = 0xAC00413C;
        r[2] = kWriteLedPort;
        r[4] = r[13];
        jump_to_subroutine(kWriteLedPort, 0xAC004146);
        delay_loop(cpu, 4, r[12], 0xAC004148);
        r[2] = kWriteLedPort;
        r[0] = 0xAC004150;
        r[3] = kWriteLedPort;
        r[4] = 0;
        jump_to_subroutine(kWriteLedPort, 0xAC00415A);
        delay_loop(cpu, 4, r[12], 0xAC00415C);
        r[11] += 1;
    }
    r[2] = kProbeDevices;
    r[0] = 0xAC00416C;
    r[3] = kProbeDevices;
    jump_to_subroutine(kProbeDevices, 0xAC004174);
    r[2] = kLedPattern;
    r[12] = 1;
    bus::store<uint8_t>(kLedPattern, 1);
    r[11] = kGameStarted;
    r[8] = kSerialPresent0;
    bus::store<uint32_t>(kGameStarted, r[10]);
    bus::store<uint32_t>(r[15], r[10]);  // the pass counter

    for (;;) {
        r[2] = kHeartbeat;
        r[0] = 0xAC004188;
        r[3] = kHeartbeat;
        jump_to_subroutine(kHeartbeat, 0xAC004190);
        r[3] = kProbeDispatch;
        r[0] = 0xAC00419C;
        r[10] = bus::load<uint32_t>(r[15]);
        r[9] = r[13];
        r[10] &= r[12];
        r[2] = kProbeDispatch;
        r[4] = r[10];
        jump_to_subroutine(kProbeDispatch, 0xAC0041A4);
        cpu.t = r[0] == 0;
        if (!cpu.t) {
            r[9] = 254;
            r[0] = 0xAC0041AC;
            r[5] = r[15];
            r[9] = kMonitorRead;
            r[5] += 4;
            r[4] = r[10];
            jump_to_subroutine(kMonitorRead, 0xAC0041B8);
            r[9] = r[0];
        }
        cpu.t = r[9] == r[13];
        if (!cpu.t) {
            r[2] = 318;
            r[0] = 0xAC0041C4;
            r[2] = kMonitorHandle;
            r[5] = r[15];
            r[3] = kMonitorHandle;
            r[5] += 4;
            r[4] = r[9];
            jump_to_subroutine(kMonitorHandle, 0xAC0041D0);
        }
        r[2] = bus::load<uint32_t>(r[11]);
        cpu.t = r[2] == 0;
        if (cpu.t) {
            r[3] = kBoardId;
            r[0] = bus::load<uint32_t>(kBoardId);
            cpu.t = (r[0] & 0x80) == 0;
            if (!cpu.t) {
                r[1] = bus::load<uint32_t>(r[8]);
                cpu.t = r[1] == 0;
                if (!cpu.t) {
                    r[2] = kMonitorBefore;
                    r[0] = 0xAC0041E8;
                    r[3] = kMonitorBefore;
                    jump_to_subroutine(kMonitorBefore, 0xAC0041F2);
                }
                r[2] = kWriteLedPort;
                r[0] = 0xAC0041F8;
                r[3] = kWriteLedPort;
                r[4] = r[13];
                jump_to_subroutine(kWriteLedPort, 0xAC004200);
                r[2] = kSwitchToEntry;
                r[0] = 0xAC004204;
                r[3] = kSwitchToEntry;
                jump_to_subroutine(kSwitchToEntry, 0xAC00420E);
                r[2] = bus::load<uint32_t>(r[8]);
                cpu.t = r[2] == 0;
                if (!cpu.t) {
                    r[2] = kMonitorAfter;
                    r[0] = 0xAC004218;
                    r[3] = kMonitorAfter;
                    jump_to_subroutine(kMonitorAfter, 0xAC004222);
                }
                bus::store<uint32_t>(r[11], r[12]);
            }
        }
        r[2] = bus::load<uint32_t>(r[15]) + 1;
        bus::store<uint32_t>(r[15], r[2]);
        loop_back_edge(0xAC004182);
    }
}

// boot_shim_bounce_bit_tick: every 4096th call moves the lit LED one bit (bouncing between bit 0 and bit 7) and
// tail-jumps to the LED writer with the new pattern.
ExitsThroughPc tick_heartbeat(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    push(cpu, r[14]);
    r[4] = kHeartbeatCounter;
    r[2] = kHeartbeatPeriodMask;
    r[3] = bus::load<uint32_t>(kHeartbeatCounter);
    cpu.t = (r[2] & r[3]) == 0;
    r[3] += 1;
    bus::store<uint32_t>(kHeartbeatCounter, r[3]);
    if (!cpu.t) {
        r[14] = pop(cpu);
        cpu.pc = cpu.pr;
        return {};
    }
    r[4] = kLedDirection;
    r[14] = kLedPattern;
    r[3] = bus::load<uint32_t>(kLedDirection);
    cpu.t = r[3] == 0;
    if (cpu.t) {
        r[3] = static_cast<uint32_t>(bus::load<int8_t>(kLedPattern)) << 1;
        bus::store<uint8_t>(kLedPattern, static_cast<uint8_t>(r[3]));
    } else {
        r[0] = bus::load<uint8_t>(kLedPattern) >> 1;
        bus::store<uint8_t>(kLedPattern, static_cast<uint8_t>(r[0]));
    }
    r[3] = static_cast<uint32_t>(bus::load<int8_t>(kLedPattern));
    cpu.t = r[3] == 0;
    if (cpu.t) {  // the bit fell off one end: restart from the other and turn round
        r[2] = bus::load<uint32_t>(kLedDirection);
        cpu.t = r[2] == 0;
        r[3] = cpu.t ? 128 : 1;
        bus::store<uint8_t>(kLedPattern, static_cast<uint8_t>(r[3]));
        r[1] = ~bus::load<uint32_t>(kLedDirection);
        bus::store<uint32_t>(kLedDirection, r[1]);
    }
    r[3] = 1034;
    r[0] = 0xAC00451C;
    r[4] = static_cast<uint32_t>(bus::load<int8_t>(kLedPattern));
    r[3] = kWriteLedPort;
    r[2] = kP2;
    r[1] = r[3];
    r[4] &= 0xFF;
    r[1] |= r[2];
    r[14] = pop(cpu);
    jump_game(r[1]);
    return {};
}

// boot_shim_probe_devices: probes the development board (unless the board id says there is none) and initialises
// the serial port at 115200 baud, recording which answered.
void probe_devices(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    push(cpu, cpu.pr);
    r[3] = kSerialPresent0;
    r[4] = 0;
    bus::store<uint32_t>(kSerialPresent0, 0);
    r[2] = kSerialPresent1;
    bus::store<uint32_t>(kSerialPresent1, 0);
    r[1] = kBoardId;
    r[0] = bus::load<uint32_t>(kBoardId) & 7;
    cpu.t = r[0] == 7;
    r[4] = r[0];
    if (!cpu.t) {
        r[3] = 2288;
        r[0] = 0xAC00454C;
        r[3] = kBoardProbe;
        r[0] = kP2;
        jump_to_subroutine(kBoardProbe, 0xAC004556);
        cpu.t = r[0] == 0;
        if (cpu.t) {
            r[2] = kSerialPresent0;
            r[3] = 1;
            bus::store<uint32_t>(kSerialPresent0, 1);
        }
    }
    r[1] = 5164;
    r[0] = 0xAC004564;
    r[3] = kP2;
    r[1] = kSerialInit;
    r[5] = kSerialBaudRate;
    r[2] = kSerialInit;
    r[4] = 0;
    jump_to_subroutine(kSerialInit, 0xAC004572);
    cpu.t = r[0] == 0;
    if (cpu.t) {
        r[3] = kSerialPresent1;
        r[2] = 1;
        bus::store<uint32_t>(kSerialPresent1, 1);
    }
    cpu.pr = pop(cpu);
}

// boot_shim_probe_dispatch: polls the monitor routine of the port that answered (r4 = 0 or 1); returns its result,
// or 0 when none runs.
void probe_dispatch(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    push(cpu, cpu.pr);
    r[15] -= 4;
    r[2] = kSerialPresent0;
    bus::store<uint32_t>(r[15], r[4]);
    r[3] = bus::load<uint32_t>(kSerialPresent0);
    cpu.t = r[3] == 0;
    r[4] = 0;
    if (!cpu.t) {
        r[3] = bus::load<uint32_t>(r[15]);
        cpu.t = r[3] == 0;
        if (cpu.t) {
            r[3] = 2166;
            r[0] = 0xAC0047B4;
            r[2] = kP2;
            r[3] = kMonitorPoll0;
            r[1] = kMonitorPoll0;
            jump_to_subroutine(kMonitorPoll0, 0xAC0047C0);
            r[4] = r[0];
        }
    }
    r[2] = kSerialPresent1;
    r[3] = bus::load<uint32_t>(kSerialPresent1);
    cpu.t = r[3] == 0;
    if (!cpu.t) {
        r[0] = bus::load<uint32_t>(r[15]);
        cpu.t = r[0] == 1;
        if (cpu.t) {
            r[2] = 4268;
            r[0] = 0xAC0047D4;
            r[3] = kP2;
            r[2] = kMonitorPoll1;
            r[1] = kMonitorPoll1;
            jump_to_subroutine(kMonitorPoll1, 0xAC0047E0);
            r[4] = r[0];
        }
    }
    r[15] += 4;
    cpu.pr = pop(cpu);
    r[0] = r[4];
}

// sys_init_handler_tables: clears the system area and the shims' source copy, copies the exception return routine
// to 8C00FA20 and the vector stub to the three vectors, points the stubs at the exception and interrupt entries, and
// fills the handler table with the default handler.
void init_handler_tables(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    push(cpu, r[14]);
    r[0] = 0xAC0049A4;
    push(cpu, r[13]);
    push(cpu, cpu.pr);
    r[3] = kFillWords;
    r[14] = kP2;
    r[6] = kSystemAreaWords;
    r[4] = kVectorBase;
    r[2] = kFillWords;
    r[5] = 0;
    jump_to_subroutine(kFillWords, 0xAC0049B2);
    r[0] = 0xAC0049B8;
    r[3] = kFillWords;
    r[6] = kProgramStartWords;
    r[2] = kFillWords;
    r[4] = kProgramStart;
    r[5] = 0;
    jump_to_subroutine(kFillWords, 0xAC0049C4);
    r[0] = 0xAC0049CC;
    r[13] = kReturnRoutine;
    r[3] = kCopyWords;
    r[0] = 0xAC0049D8;
    r[2] = kCopyWords;
    r[5] = kReturnRoutineSource;
    r[6] = kReturnRoutineWords;
    r[4] = r[13];
    jump_to_subroutine(kCopyWords, 0xAC0049DC);
    // The copied routine's literal (the saved words) and the event entry's two words.
    r[0] = 0xAC0049E0;
    r[2] = 0xAC004C20;
    r[0] = 0xAC0049E8;
    r[3] = kReturnRoutineLiteral;
    r[2] = kSavedWords;
    bus::store<uint32_t>(kReturnRoutineLiteral, kSavedWords);
    r[0] = 0xAC0049F4;
    r[3] = kReturnRoutineAddress;
    r[2] = kSavedWordsEndAddress;
    r[0] = 0xAC0049FC;
    bus::store<uint32_t>(kReturnRoutineAddress, r[13]);
    r[3] = kSavedWordsEnd;
    r[0] = 0xAC004A08;
    bus::store<uint32_t>(kSavedWordsEndAddress, kSavedWordsEnd);
    // The vector stub, three times.
    r[2] = kCopyWords;
    r[13] = kVectorStubSource;
    r[0] = 0xAC004A14;
    r[3] = kCopyWords;
    r[6] = kVectorStubWords;
    r[4] = kGeneralVector;
    r[5] = r[13];
    jump_to_subroutine(kCopyWords, 0xAC004A1A);
    r[0] = 0xAC004A20;
    r[2] = kCopyWords;
    r[4] = kTlbVector;
    r[3] = kCopyWords;
    r[6] = kVectorStubWords;
    r[5] = r[13];
    jump_to_subroutine(kCopyWords, 0xAC004A2C);
    r[0] = 0xAC004A30;
    r[2] = kCopyWords;
    r[4] = kInterruptVector;
    r[3] = kCopyWords;
    r[6] = kVectorStubWords;
    r[14] |= r[3];
    r[5] = r[13];
    jump_to_subroutine(kCopyWords, 0xAC004A3E);
    // Where each stub jumps.
    r[6] = kExceptionEntry;
    r[0] = 0xAC004A4C;
    r[5] = kCachedMask;
    r[3] = kVectorStubSource;
    r[0] = 0xAC004A50;
    r[2] = kGeneralVector;
    r[4] = kVectorEntryWord;
    r[3] = r[6] & r[5];
    r[2] += r[4];
    bus::store<uint32_t>(r[2], r[3]);
    r[6] &= r[5];
    r[2] = kTlbVector;
    r[0] = 0xAC004A70;
    r[2] += r[4];
    bus::store<uint32_t>(r[2], r[6]);
    r[2] = kInterruptEntry;
    r[3] = kInterruptVector;
    r[4] += r[3];
    r[1] = r[2];
    r[5] &= r[1];
    bus::store<uint32_t>(r[4], r[5]);
    // Every handler slot gets the default handler.
    r[6] = kHandlerCount;
    r[4] = kHandlerTable;
    r[5] = 0;
    for (;;) {
        r[3] = kDefaultHandler;
        r[0] = 0xAC004A80;
        r[5] += 1;
        cpu.t = static_cast<int32_t>(r[5]) >= static_cast<int32_t>(r[6]);
        r[2] = r[3];
        bus::store<uint32_t>(r[4], r[3]);
        r[4] += 4;
        if (cpu.t) break;
        loop_back_edge(0xAC004A7C);
    }
    cpu.pr = pop(cpu);
    r[13] = pop(cpu);
    r[14] = pop(cpu);
}

// boot_shim_init_context_slots: clears context slot 0 and gives it the initial VBR, SSR and FPSCR, copies it to the
// other seven slots, sets each slot's stack pointer, spc and task word, makes slot 0 current and records event code 0.
void init_context_slots(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    push(cpu, r[14]);
    r[6] = kSlotWords;
    push(cpu, r[13]);
    push(cpu, r[12]);
    r[12] = 0;
    push(cpu, r[11]);
    r[4] = r[12];
    push(cpu, r[10]);
    r[5] = r[12];
    push(cpu, r[9]);
    push(cpu, r[8]);
    push(cpu, cpu.pr);
    r[14] = kContextSlots;
    for (;;) {
        r[3] = r[14];
        r[5] += 1;
        r[3] += r[4];
        cpu.t = static_cast<int32_t>(r[5]) >= static_cast<int32_t>(r[6]);
        bus::store<uint32_t>(r[3], r[12]);
        r[4] += 4;
        if (cpu.t) break;
        loop_back_edge(0xAC004B32);
    }
    r[3] = kVectorBase;
    r[0] = kSlotVbr;
    r[2] = kInitialSsr;
    r[11] = kContextSlotCount;
    bus::store<uint32_t>(r[14] + kSlotVbr, r[3]);
    r[0] = kSlotSsr;
    r[3] = kInitialFpscr;
    r[8] = 1;
    r[13] = kContextSlotBytes;
    bus::store<uint32_t>(r[14] + kSlotSsr, r[2]);
    r[0] = kSlotFpscr;
    r[9] = kP2;
    r[10] = r[13];
    bus::store<uint32_t>(r[14] + kSlotFpscr, r[3]);
    // Slots 1..7 start as copies of slot 0.
    for (;;) {
        r[2] = kCopyWords;
        r[0] = 0xAC004B60;
        r[5] = kContextSlots;
        r[6] = 128;
        r[3] = r[2] | r[9];
        r[4] = r[5] + r[10];
        jump_to_subroutine(kCopyWords, 0xAC004B70);
        r[8] += 1;
        cpu.t = static_cast<int32_t>(r[8]) >= static_cast<int32_t>(r[11]);
        r[10] += r[13];
        if (cpu.t) break;
        loop_back_edge(0xAC004B5C);
    }
    r[8] = kTaskWordStep;
    r[4] = r[12];
    r[5] = kSlotTaskWord;
    r[10] = r[12];
    r[6] = r[12];
    r[7] = r[13];
    for (;;) {
        r[2] = kContextSlots;
        r[3] = r[14] + kSlotStackPointer;
        r[0] = r[14];
        r[2] += r[7];
        r[3] += r[4];
        bus::store<uint32_t>(r[3], r[2]);  // the slot's stack starts at the next slot
        r[0] += kSlotSpc;
        r[3] = kContextSlots;
        r[10] += 1;
        r[7] += r[13];
        cpu.t = static_cast<int32_t>(r[10]) >= static_cast<int32_t>(r[11]);
        r[3] += r[4];
        r[3] += r[5];
        bus::store<uint32_t>(r[0] + r[4], r[3]);
        r[2] = kContextSlots;
        r[3] = kTaskWordBase;
        r[2] += r[4];
        r[3] |= r[6];
        r[2] += r[5];
        bus::store<uint32_t>(r[2], r[3]);
        r[6] += r[8];
        r[4] += r[13];
        if (cpu.t) break;
        loop_back_edge(0xAC004B84);
    }
    r[3] = kVectorBaseCached;
    r[0] = 0xAC004BCC;
    r[1] = kTrapContext;
    bus::store<uint32_t>(r[14] + kSlotStackPointer, r[3]);
    r[3] = kEventCode;
    r[2] = kContextSlots;
    bus::store<uint32_t>(kTrapContext, r[2]);
    bus::store<uint32_t>(kEventCode, r[12]);
    r[3] = kSaveEventCode;
    r[1] = kCurrentContext;
    bus::store<uint32_t>(kCurrentContext, r[2]);
    r[2] = r[3];
    r[9] |= r[2];
    jump_to_subroutine(kSaveEventCode, 0xAC004BD4);
    cpu.pr = pop(cpu);
    for (int reg = 8; reg <= 14; ++reg) r[reg] = pop(cpu);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0xAC010000, boot_entry, game::engine::relocate_boot_shims)
VS2_GAME_FUNCTION(0xAC004000, boot_shim_reset_entry, game::engine::reset_entry)
VS2_GAME_FUNCTION(0xAC0044D4, boot_shim_bounce_bit_tick, game::engine::tick_heartbeat)
VS2_GAME_FUNCTION(0xAC004530, boot_shim_probe_devices, game::engine::probe_devices)
VS2_GAME_FUNCTION(0xAC00479A, boot_shim_probe_dispatch, game::engine::probe_dispatch)
VS2_GAME_FUNCTION(0xAC004998, sys_init_handler_tables, game::engine::init_handler_tables)
VS2_GAME_FUNCTION(0xAC004B18, boot_shim_init_context_slots, game::engine::init_context_slots)
