// The system's exception and interrupt entry (the start-up shims at 8C004000 and the vector stubs at VBR+0x100,
// +0x400, +0x600 that jump into them), and the context switch the boot code uses to start the game.
//
// An event saves every register of the interrupted code into the current context slot (8C00FA1C points at it):
// r0..r15 of the handler's bank (r0/r1 as the vector stub pushed them), the control registers, both FPU banks as
// pair moves, then the other bank's r0..r7. The handler is called through the table at 8C00F5C0 with the event
// code; when it returns 0 the context is reloaded and the interrupted code resumes (rte through the small routine
// copied to 8C00FA20); otherwise the event is recorded and control returns to the boot context at AC00F560.
//
// This is hand-written code with no calling convention, entered from the vector stubs and leaving with rte, so
// every function here is bound at register level and does exactly what the original does to every register - in
// particular a bank switch (set_sr) happens at the same point, and FPU moves honour FPSCR.SZ like the originals.
#include "abi.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kInterruptEvent = 0xFF000028;       // INTEVT
constexpr uint32_t kEventCode = 0x8C00FA18;            // word: the event code of the event being handled
constexpr uint32_t kCurrentContext = 0x8C00FA1C;       // word: the context slot of the running code
constexpr uint32_t kHandlerTable = 0x8C00F5C0;         // one handler per 0x20 of event code
constexpr uint32_t kEventStackPointer = 0xAC00F59C;    // word: r15 for event handling (the boot context's r15)
constexpr uint32_t kBootContext = 0xAC00F560;          // the boot code's registers while the game runs
constexpr uint32_t kContextSlots = 0x8C00E000;         // 0x200-byte register contexts
constexpr uint32_t kCurrentSlotIndex = 0xAC00F528;     // word: the slot the game runs in
constexpr uint32_t kContextSlotShift = 9;
constexpr uint32_t kGameEntrySpc = 0x8C00E078;         // slot 0's saved spc: where the game starts
constexpr uint32_t kGameEntry = 0x0C020000;
// Words the boot code fills in (sys_init_handler_tables): the return routine at 8C00FA20 and the end of the
// three words it reloads r2, r1, r0 from.
constexpr uint32_t kReturnRoutineAddress = 0xAC004E04;
constexpr uint32_t kSavedWordsEnd = 0xAC004E08;
constexpr uint32_t kSavedWords = 0x8C00FA30;           // r2, r1, r0 for the return routine
constexpr uint32_t kFpuPairMoves = 0x00300000;         // FPSCR.FR | FPSCR.SZ

constexpr uint32_t kVectorDispatch = 0x8C004058;       // sys_event_vector_dispatch
constexpr uint32_t kSaveEventCode = 0xAC004268;        // sys_save_event_code
constexpr uint32_t kSaveContextEntry = 0x8C00FA14;     // word: the entry the vector stub jumps to
constexpr uint32_t kAfterDispatch = 0xAC004CFC;        // return addresses of the two calls
constexpr uint32_t kAfterSaveEventCode = 0xAC004D06;
constexpr uint32_t kSwitchTail = 0xAC004D3C;           // where boot_shim_switch_to_entry jumps (its r0)

// Context slot layout.
enum ContextOffset : uint32_t {
    kSlotStackPointer = 60,   // r0..r15 at 0..60
    kSlotBankedRegisters = 64,  // the other bank's r0..r7
    kSlotFloatBank1 = 128,    // the bank that is current after FPSCR.FR is set
    kSlotControl = 96,        // mach, macl, pr, gbr, vbr, ssr, spc
    kSlotFloatComm = 192,     // fpul, fpscr
    kSlotFloatBank0 = 200,
};

// fmov.s frN,@-rA: a pair move (frN, frN+1 or xd) when FPSCR.SZ is set. Returns the lowered address.
uint32_t push_float(Sh4Ctx& cpu, uint32_t address, int reg) {
    if (cpu.fpscr & FPSCR_SZ) {
        const uint32_t* pair = dpair(&cpu, reg);
        address -= 8;
        bus::store<uint32_t>(address, pair[0]);
        bus::store<uint32_t>(address + 4, pair[1]);
    } else {
        address -= 4;
        bus::store<uint32_t>(address, cpu.fr.u[reg]);
    }
    return address;
}

// fmov.s @rA+,frN, the same way. Returns the advanced address.
uint32_t pop_float(Sh4Ctx& cpu, uint32_t address, int reg) {
    if (cpu.fpscr & FPSCR_SZ) {
        uint32_t* pair = dpair(&cpu, reg);
        pair[0] = bus::load<uint32_t>(address);
        pair[1] = bus::load<uint32_t>(address + 4);
        return address + 8;
    }
    cpu.fr.u[reg] = bus::load<uint32_t>(address);
    return address + 4;
}

// frchg
void swap_float_banks(Sh4Ctx& cpu) { set_fpscr(&cpu, cpu.fpscr ^ FPSCR_FR); }

// The shared tail (004D74): selects the context slot of the running code, reloads every register from it and
// leaves with rte through the return routine, which reloads r2, r1, r0 last.
void resume_current_context(Sh4Ctx& cpu) {
    cpu.r[0] = kContextSlots;
    cpu.r[1] = bus::load<uint32_t>(kCurrentSlotIndex) << kContextSlotShift;
    cpu.r[0] += cpu.r[1];
    cpu.r[1] = kCurrentContext;
    bus::store<uint32_t>(kCurrentContext, cpu.r[0]);
    uint32_t p = cpu.r[0] + kSlotBankedRegisters;
    for (int reg = 0; reg < 8; ++reg, p += 4) cpu.rbank[reg] = bus::load<uint32_t>(p);
    p += 32;  // kSlotFloatBank1
    for (int reg = 0; reg < 16; reg += 2) p = pop_float(cpu, p, reg);
    p += 8;   // kSlotFloatBank0
    swap_float_banks(cpu);
    for (int reg = 0; reg < 16; reg += 2) p = pop_float(cpu, p, reg);
    p -= 72;  // kSlotFloatComm
    cpu.fpul = bus::load<uint32_t>(p);
    set_fpscr(&cpu, bus::load<uint32_t>(p + 4));
    p += 8 - 104;  // kSlotControl
    cpu.mach = bus::load<uint32_t>(p);
    cpu.macl = bus::load<uint32_t>(p + 4);
    cpu.pr = bus::load<uint32_t>(p + 8);
    cpu.gbr = bus::load<uint32_t>(p + 12);
    cpu.vbr = bus::load<uint32_t>(p + 16);
    cpu.ssr = bus::load<uint32_t>(p + 20);
    cpu.spc = bus::load<uint32_t>(p + 24);
    p += 28 - 112;  // r3
    for (int reg = 3; reg <= 15; ++reg, p += 4) cpu.r[reg] = bus::load<uint32_t>(p);
    p -= 64;        // r0
    // The return routine reloads r2, r1, r0 from the words below kSavedWordsEnd (r0 highest).
    cpu.r[1] = bus::load<uint32_t>(kSavedWordsEnd);
    for (int word = 0; word < 3; ++word, p += 4) {
        cpu.r[2] = bus::load<uint32_t>(p);
        cpu.r[1] -= 4;
        bus::store<uint32_t>(cpu.r[1], cpu.r[2]);
    }
    cpu.r[0] = bus::load<uint32_t>(kReturnRoutineAddress);
    jump_game(cpu.r[0]);
}

// sys_event_entry_save_context_and_dispatch_thunk (8C00FA00, the vector stub's body): pushes r0 and r1 and jumps
// to the entry that saves the context.
ExitsThroughPc enter_event(Sh4Ctx& cpu) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], cpu.r[0]);
    cpu.r[0] = bus::load<uint32_t>(kSaveContextEntry);
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], cpu.r[1]);
    jump_game(cpu.r[0]);
    return {};
}

// sys_event_entry_save_context_and_dispatch (the interrupt entry, VBR+0x600): latches INTEVT as the event code,
// saves the context, runs the handler on the event stack, then resumes the interrupted code (handler result 0) or
// records the event and returns to the boot context.
ExitsThroughPc save_context_and_dispatch(Sh4Ctx& cpu) {
    cpu.r[0] = kInterruptEvent;
    cpu.r[1] = bus::load<uint32_t>(kInterruptEvent);
    cpu.r[0] = kEventCode;
    bus::store<uint32_t>(kEventCode, cpu.r[1]);
    cpu.r[1] = kCurrentContext;
    uint32_t p = bus::load<uint32_t>(kCurrentContext) + kSlotStackPointer;
    for (int reg = 14; reg >= 2; --reg) {
        p -= 4;
        bus::store<uint32_t>(p, cpu.r[reg]);
    }
    for (int pushed = 0; pushed < 2; ++pushed) {  // r1, then r0, as the vector stub pushed them
        cpu.r[1] = bus::load<uint32_t>(cpu.r[15]);
        cpu.r[15] += 4;
        p -= 4;
        bus::store<uint32_t>(p, cpu.r[1]);
    }
    p += kSlotStackPointer;
    bus::store<uint32_t>(p, cpu.r[15]);
    p += 64;
    const uint32_t control[] = {cpu.spc, cpu.ssr, cpu.vbr, cpu.gbr, cpu.pr, cpu.macl, cpu.mach};
    for (const uint32_t value : control) {
        p -= 4;
        bus::store<uint32_t>(p, value);
    }
    p += 104;
    p -= 4;
    bus::store<uint32_t>(p, cpu.fpscr);
    p -= 4;
    bus::store<uint32_t>(p, cpu.fpul);
    cpu.r[1] = kFpuPairMoves;
    cpu.r[2] = cpu.fpscr | kFpuPairMoves;
    set_fpscr(&cpu, cpu.r[2]);
    p += 72;
    for (int reg = 14; reg >= 0; reg -= 2) p = push_float(cpu, p, reg);
    p -= 8;
    swap_float_banks(cpu);
    for (int reg = 14; reg >= 0; reg -= 2) p = push_float(cpu, p, reg);
    p -= 32;
    for (int reg = 7; reg >= 0; --reg) {
        p -= 4;
        bus::store<uint32_t>(p, cpu.rbank[reg]);
    }
    cpu.r[0] = p;
    cpu.r[0] = kEventStackPointer;
    cpu.r[15] = bus::load<uint32_t>(kEventStackPointer);
    cpu.r[0] = kVectorDispatch;
    jump_to_subroutine(kVectorDispatch, kAfterDispatch);
    cpu.t = cpu.r[0] == 0;
    if (cpu.t) {
        resume_current_context(cpu);
        return {};
    }

    cpu.r[0] = kSaveEventCode;
    jump_to_subroutine(kSaveEventCode, kAfterSaveEventCode);
    // Back to the boot context: r1..r14, then mach, macl, pr, gbr, vbr and SR (which may switch the register bank:
    // r0 holds the address of the SR word when it does, as in the recompiled original), and rts.
    p = kBootContext + 4;
    for (int reg = 1; reg <= 14; ++reg, p += 4) cpu.r[reg] = bus::load<uint32_t>(p);
    p += 4;
    cpu.mach = bus::load<uint32_t>(p);
    cpu.macl = bus::load<uint32_t>(p + 4);
    cpu.pr = bus::load<uint32_t>(p + 8);
    cpu.gbr = bus::load<uint32_t>(p + 12);
    cpu.vbr = bus::load<uint32_t>(p + 16);
    cpu.r[0] = p + 20;
    set_sr(&cpu, bus::load<uint32_t>(p + 20));
    cpu.r[0] = bus::load<uint32_t>(kBootContext);
    cpu.pc = cpu.pr;
    return {};
}

// sys_event_vector_dispatch: jumps to the handler of the saved event code (table slot = code / 0x20), leaving the
// handler's address in r0 and r4 and in the word below the stack pointer.
ExitsThroughPc dispatch_event(Sh4Ctx& cpu) {
    cpu.r[15] -= 4;
    cpu.r[3] = kEventCode;
    cpu.r[2] = kHandlerTable;
    cpu.r[4] = bus::load<uint32_t>(kEventCode) >> 2;
    cpu.t = cpu.r[4] & 1;
    cpu.r[4] >>= 1;
    cpu.r[4] = bus::load<uint32_t>(cpu.r[4] + kHandlerTable);
    cpu.r[0] = cpu.r[4];
    bus::store<uint32_t>(cpu.r[15], cpu.r[4]);
    cpu.r[15] += 4;
    jump_game(cpu.r[0]);
    return {};
}

// sys_event_return_with_saved_registers (8C00FA20): reloads r2, r1, r0 and returns from the exception.
ExitsThroughPc return_from_event(Sh4Ctx& cpu) {
    cpu.r[0] = kSavedWords;
    cpu.r[2] = bus::load<uint32_t>(kSavedWords);
    cpu.r[1] = bus::load<uint32_t>(kSavedWords + 4);
    cpu.r[0] = bus::load<uint32_t>(kSavedWords + 8);
    const uint32_t resume = cpu.spc;
    set_sr(&cpu, cpu.ssr);
    cpu.pc = resume;
    return {};
}

// boot_shim_switch_to_entry: makes slot 0 start at game_entry, saves the boot code's registers into the boot
// context (r0 = the address it jumped to, r15 into the event stack word) and resumes the current slot - the game.
// Control never comes back: the game runs from here on (what the recompiled caller's return check would run).
NeverReturns switch_to_game(Sh4Ctx& cpu) {
    cpu.r[3] = kGameEntry;
    cpu.r[2] = kGameEntrySpc;
    bus::store<uint32_t>(kGameEntrySpc, kGameEntry);
    cpu.r[3] = 0xA0000000;
    cpu.r[1] = kSwitchTail;
    cpu.r[0] = kSwitchTail;
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], cpu.r[0]);
    uint32_t p = kBootContext + 88;
    const uint32_t control[] = {get_sr(&cpu), cpu.vbr, cpu.gbr, cpu.pr, cpu.macl, cpu.mach};
    for (const uint32_t value : control) {
        p -= 4;
        bus::store<uint32_t>(p, value);
    }
    p -= 4;
    for (int reg = 14; reg >= 1; --reg) {
        p -= 4;
        bus::store<uint32_t>(p, cpu.r[reg]);
    }
    cpu.r[1] = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    bus::store<uint32_t>(p - 4, cpu.r[1]);
    cpu.r[0] = kEventStackPointer;
    bus::store<uint32_t>(kEventStackPointer, cpu.r[15]);
    resume_current_context(cpu);
    for (;;) jump_game(cpu.pc);
}

}  // namespace
}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x8C00FA00, sys_event_entry_save_context_and_dispatch_thunk, game::engine::enter_event)
VS2_GAME_FUNCTION(0xAC004C66, sys_event_entry_save_context_and_dispatch, game::engine::save_context_and_dispatch)
VS2_GAME_FUNCTION(0xAC004058, sys_event_vector_dispatch, game::engine::dispatch_event)
VS2_GAME_FUNCTION(0x8C00FA20, sys_event_return_with_saved_registers, game::engine::return_from_event)
VS2_GAME_FUNCTION(0xAC00493A, boot_shim_switch_to_entry, game::engine::switch_to_game)
