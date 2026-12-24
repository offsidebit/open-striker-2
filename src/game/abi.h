// How a hand-written game function replaces its original.
//
// A rewrite is ordinary typed C++:
//
//     uint32_t memset(uint32_t dst, uint8_t value, uint32_t count);
//
// and one line binds it to the game's calling convention and to the address
// the original lives at:
//
//     VS2_GAME_FUNCTION(0x0C03CE68, mem_set_bytes, libc::memset)
//
// Every call of 0C03CE68 then reaches the binding (VS2_NATIVE_ENTRY). With
// VS2_CHECK_REWRITES set, each binding also runs the original code on the same
// state and compares (src/game/rewrite_check.cpp, src/cpu/original.cpp).
//
// Guest pointers are plain 32-bit SH-4 addresses (uint32_t); memory is read
// and written through R8/R16/R32/W8/W16/W32 like the original does.
#pragma once
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <tuple>
#include <type_traits>
#include <utility>
#include "rc_runtime.h"
#include "guest.h"

namespace vs2::game {

// The caller's "current object": many game functions work on an object their
// caller left in r14 instead of passing it as an argument (docs/02, ABI
// notes). A rewrite of such a function takes a ContextPointer parameter; the
// binding fills it from r14 and it uses no argument register.
struct ContextPointer {
    uint32_t address;
};

// Any other structure is passed by value on the stack, word by word, although argument registers may be free. The
// smallest one: some functions take a single packed word that way.
struct StackWord {
    uint32_t value;
};

// The arguments of the functions with a variable number of them, which are all on the stack too: the text's format and
// the values it prints. Values that the format does not mention are left out.
struct PrintfWords {
    uint32_t format;
    uint32_t values[6] = {};
};

// Two consecutive floats of the original: a point on the pitch.
struct PointXZ {
    float x = 0.0f, z = 0.0f;
};

namespace abi {
// load / store of a value whose address the original passes: a number, or a structure (of whole words, half-words or bytes).
template <typename T>
using UnitOf = std::conditional_t<sizeof(T) % 4 == 0, uint32_t, std::conditional_t<sizeof(T) % 2 == 0, uint16_t, uint8_t>>;
template <typename T>
T load_value(uint32_t address) {
    if constexpr (std::is_class_v<T>) {
        using Unit = UnitOf<T>;
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % sizeof(Unit) == 0);
        Unit units[sizeof(T) / sizeof(Unit)];
        for (uint32_t i = 0; i < sizeof(T) / sizeof(Unit); ++i) units[i] = load<Unit>(address + sizeof(Unit) * i);
        T value;
        std::memcpy(&value, units, sizeof value);
        return value;
    } else {
        return load<T>(address);
    }
}
template <typename T>
void store_value(uint32_t address, const T& value) {
    if constexpr (std::is_class_v<T>) {
        using Unit = UnitOf<T>;
        Unit units[sizeof(T) / sizeof(Unit)];
        std::memcpy(units, &value, sizeof value);
        for (uint32_t i = 0; i < sizeof(T) / sizeof(Unit); ++i) store<Unit>(address + sizeof(Unit) * i, units[i]);
    } else {
        store<T>(address, value);
    }
}
}  // namespace abi

// A value in guest memory as an argument for a `T&` parameter of a GameFunction: the function works on a copy, which
// goes back to memory when it returns, if it changed. Written `guest_ref<float>(address)`.
template <typename T>
class guest_ref {
public:
    explicit guest_ref(uint32_t address) : address_(address), before_(abi::load_value<T>(address)), value_(before_) {}
    ~guest_ref() { write_back(); }
    void write_back() {
        if (std::memcmp(&value_, &before_, sizeof(T)) == 0) return;
        abi::store_value<T>(address_, value_);
        before_ = value_;
    }
    guest_ref(const guest_ref&) = delete;
    guest_ref& operator=(const guest_ref&) = delete;
    operator T&() { return value_; }
    uint32_t address() const { return address_; }

private:
    uint32_t address_;
    T before_, value_;
};

namespace abi {

// A parameter `T&` is the address of a value in the original: an integer argument.
//
// SH-4 calling convention (Renesas / GCC): integer and pointer arguments in
// r4..r7, single-precision float arguments in fr4..fr11, an integer result in
// r0, a float result in fr0. Callee-saved: r8..r15, pr, fr12..fr15.
//
// Arguments past those registers, integers and floats together, are words on
// the stack in the order of the parameters: the first of them is at @(0,r15)
// when the callee is entered. A type smaller than a word is its low bytes.
template <typename T>
constexpr bool kFloatArg = std::is_floating_point_v<T>;
template <typename T>
constexpr int kArgClass = std::is_same_v<T, ContextPointer> ? 2
                          : std::is_class_v<T>              ? 3
                          : kFloatArg<T>                    ? 1
                                                            : 0;
template <typename T>
constexpr size_t kArgWords = std::is_class_v<T> ? sizeof(T) / 4 : 1;

// Register index of argument I: arguments of the same class before it.
template <size_t I, typename... A>
constexpr size_t register_slot() {
    constexpr int argClass[] = {kArgClass<A>..., 0};
    size_t n = 0;
    for (size_t k = 0; k < I; ++k) n += argClass[k] == argClass[I];
    return n;
}

// Whether argument I does not fit in the registers of its class.
template <size_t I, typename... A>
constexpr bool on_stack() {
    constexpr int argClass[] = {kArgClass<A>..., 0};
    if (argClass[I] >= 2) return argClass[I] == 3;   // the context has its register, a structure never has one
    return register_slot<I, A...>() >= (argClass[I] == 1 ? 8 : 4);
}

// Index of argument I among the words on the stack: how many words the arguments before it have there. With I = the
// number of arguments, how many words the call has there.
template <size_t I, typename... A>
constexpr size_t stack_slot() {
    if constexpr (I == 0)
        return 0;
    else
        return stack_slot<I - 1, A...>() +
               (on_stack<I - 1, A...>() ? kArgWords<std::tuple_element_t<I - 1, std::tuple<A...>>> : 0);
}
template <typename... A>
constexpr uint32_t kStackBytes = 4 * static_cast<uint32_t>(stack_slot<sizeof...(A), A...>());

template <typename T, size_t I, typename... A>
auto argument(const Sh4Ctx* c) {
    constexpr size_t slot = register_slot<I, A...>();
    if constexpr (std::is_same_v<T, ContextPointer>) {
        return ContextPointer{c->r[14]};
    } else if constexpr (std::is_reference_v<T>) {
        constexpr uint32_t offset = 4 * static_cast<uint32_t>(stack_slot<I, A...>());
        return guest_ref<std::remove_reference_t<T>>(on_stack<I, A...>() ? load<uint32_t>(c->r[15] + offset)
                                                                         : c->r[4 + slot]);
    } else if constexpr (on_stack<I, A...>()) {
        constexpr uint32_t offset = 4 * static_cast<uint32_t>(stack_slot<I, A...>());
        if constexpr (std::is_class_v<T>) {
            uint32_t words[kArgWords<T>];
            for (uint32_t i = 0; i < kArgWords<T>; ++i) words[i] = load<uint32_t>(c->r[15] + offset + 4 * i);
            T value;
            std::memcpy(&value, words, sizeof value);
            return value;
        } else if constexpr (kFloatArg<T>) {
            return load<float>(c->r[15] + offset);
        } else {
            return static_cast<T>(load<uint32_t>(c->r[15] + offset));
        }
    } else if constexpr (kFloatArg<T>) {
        return c->fr.f[4 + slot];
    } else {
        return static_cast<T>(c->r[4 + slot]);
    }
}

template <typename R, typename... A>
constexpr size_t arity(R (*)(A...)) {
    return sizeof...(A);
}

template <typename R, typename... A, size_t... I>
void invoke(R (*fn)(A...), Sh4Ctx* c, std::index_sequence<I...>) {
    if constexpr (std::is_void_v<R>) {
        fn(argument<A, I, A...>(c)...);
    } else if constexpr (kFloatArg<R>) {
        c->fr.f[0] = fn(argument<A, I, A...>(c)...);
    } else {
        c->r[0] = static_cast<uint32_t>(fn(argument<A, I, A...>(c)...));
    }
}

// Stores `value` as argument I of a call with parameter types A... . Room for the words on the stack is already made.
template <size_t I, typename... A, typename T>
void set_argument(Sh4Ctx* c, T value) {
    constexpr size_t slot = register_slot<I, A...>();
    if constexpr (std::is_same_v<T, ContextPointer>) {
        c->r[14] = value.address;
    } else if constexpr (on_stack<I, A...>()) {
        constexpr uint32_t offset = 4 * static_cast<uint32_t>(stack_slot<I, A...>());
        if constexpr (std::is_class_v<T>) {
            uint32_t words[kArgWords<T>];
            std::memcpy(words, &value, sizeof value);
            for (uint32_t i = 0; i < kArgWords<T>; ++i) store<uint32_t>(c->r[15] + offset + 4 * i, words[i]);
        } else if constexpr (kFloatArg<T>) {
            store<float>(c->r[15] + offset, value);
        } else {
            store<uint32_t>(c->r[15] + offset, static_cast<uint32_t>(value));
        }
    } else if constexpr (kFloatArg<T>) {
        c->fr.f[4 + slot] = value;
    } else {
        c->r[4 + slot] = static_cast<uint32_t>(value);
    }
}

// Puts the arguments of a call where the callee looks for them. The caller restores r15 after the call.
template <typename... A, size_t... I>
void set_arguments([[maybe_unused]] Sh4Ctx* c, std::index_sequence<I...>, A... args) {
    c->r[15] -= kStackBytes<A...>;
    (set_argument<I, A...>(c, args), ...);
}

// A copy of a C++ variable on the game's stack while a function that takes its address runs. Only a copy the function
// changed is stored back: a variable passed both as input and as output has two copies, and the input's must not
// replace the result.
template <typename T>
class OnStack {
public:
    explicit OnStack(T& value) : value_(value), before_(value), savedSp_(g_cpu.r[15]) {
        g_cpu.r[15] = (savedSp_ - sizeof(T)) & ~3u;
        address_ = g_cpu.r[15];
        store_value<T>(address_, value);
    }
    ~OnStack() {
        const T after = load_value<T>(address_);
        if (std::memcmp(&after, &before_, sizeof(T)) != 0) value_ = after;
        g_cpu.r[15] = savedSp_;
    }
    OnStack(const OnStack&) = delete;
    OnStack& operator=(const OnStack&) = delete;
    uint32_t address() const { return address_; }

private:
    T& value_;
    const T before_;
    uint32_t savedSp_, address_;
};

}  // namespace abi

// Calls the game function at `address` (recompiled or rewritten) from native
// code, with the game's calling convention, and returns its result.
template <typename R = void, typename... A>
R call_game(uint32_t address, A... args) {
    // A return address no game code uses: the callee's rts lands here.
    constexpr uint32_t kNativeCaller = 0xFFFFFFF2u;
    Sh4Ctx* c = &g_cpu;
    const uint32_t returnAddress = c->pr, context = c->r[14], stack = c->r[15];
    abi::set_arguments<A...>(c, std::index_sequence_for<A...>{}, args...);
    c->pr = kNativeCaller;
    rc_call(c, address, kNativeCaller);
    c->pr = returnAddress;
    c->r[15] = stack;
    c->r[14] = context;   // r14 is callee-saved; a ContextPointer argument only lends it
    if constexpr (std::is_void_v<R>)
        return;
    else if constexpr (abi::kFloatArg<R>)
        return c->fr.f[0];
    else
        return static_cast<R>(c->r[0]);
}

// The safe point the recompiled code keeps on every loop back-edge (RC_CHECK_L): pending interrupt requests and due
// hardware events are looked at there, and the spin counter that lets polling loops make progress is advanced. A
// native loop calls it at the original's back-edge (`resumeAddress` = the loop head) when the loop can run while an
// interrupt request is pending - otherwise the interrupt window closes at a different moment than in the original.
inline void loop_back_edge(uint32_t resumeAddress) {
    Sh4Ctx* c = &g_cpu;
    if (c->pendingIrq | (c->cycles >= g_rcNextEvent) | RC_SPIN_TICK()) rc_events(c, resumeAddress);
}

// The back-edge of a loop listed in tools/recomp/idle_loops.txt (RC_IDLE_L in the generated code): the game waits
// there for the hardware, and in the synchronous timing model this is where emulated time passes. A rewrite of a
// function that contains such a loop calls it at the original's back-edge, with the loop head as `resumeAddress`;
// tools/recomp/recomp.py only binds such a function when its source does.
inline void idle_back_edge(uint32_t resumeAddress) { rc_idle_point(&g_cpu, resumeAddress); }

// SR.IMASK (bits 4-7), the level an interrupt request must exceed to be taken. Both go through the whole status
// register as the originals' stc/and/or/ldc sequences do; every write re-evaluates pending requests (set_sr), so a
// rewrite that masks and unmasks opens and closes the interrupt window at the same points as its original.
constexpr uint32_t kInterruptMaskShift = 4, kInterruptMaskBits = 0xF0;
inline uint32_t interrupt_mask() { return (get_sr(&g_cpu) >> kInterruptMaskShift) & 15; }
// Returns the new SR (several originals leave it in r0).
inline uint32_t set_interrupt_mask(uint32_t level) {
    const uint32_t sr = (get_sr(&g_cpu) & ~kInterruptMaskBits) | (level & 15) << kInterruptMaskShift;
    set_sr(&g_cpu, sr);
    return sr;
}

// trapa #immediate at `address` (the instruction's own address, which the exception records): the game uses
// trapa to report fatal start-up failures to the debug monitor.
inline void trap(uint32_t immediate, uint32_t address) { rc_trapa(&g_cpu, immediate, address); }

// A tail call (`jmp` after the original popped its frame and pr): calls the
// game function at `address` with the caller's own return address, as the
// original did - some callees record their return address (handler
// registration, task creation). Returns its result.
template <typename R = void, typename... A>
R tail_call_game(uint32_t address, A... args) {
    Sh4Ctx* c = &g_cpu;
    const uint32_t context = c->r[14], stack = c->r[15];
    abi::set_arguments<A...>(c, std::index_sequence_for<A...>{}, args...);
    rc_call(c, address, c->pr);
    c->r[15] = stack;
    c->r[14] = context;
    if constexpr (std::is_void_v<R>)
        return;
    else if constexpr (abi::kFloatArg<R>)
        return c->fr.f[0];
    else
        return static_cast<R>(c->r[0]);
}

// A call (`jsr`) whose callee looks at its return address (c_setjmp stores pr in a jmp_buf, the port's idle hook
// recognises its call sites): the callee sees `returnAddress`, the address after the original's `jsr` and its delay
// slot. pr is restored afterwards like call_game does (a register-level rewrite that must leave pr at the return
// address, as the original's jsr did, sets it itself).
template <typename R = void, typename... A>
R call_game_returning_to(uint32_t returnAddress, uint32_t address, A... args) {
    Sh4Ctx* c = &g_cpu;
    const uint32_t callerReturn = c->pr, context = c->r[14], stack = c->r[15];
    abi::set_arguments<A...>(c, std::index_sequence_for<A...>{}, args...);
    c->pr = returnAddress;
    rc_call(c, address, returnAddress);
    c->pr = callerReturn;
    c->r[15] = stack;
    c->r[14] = context;
    if constexpr (std::is_void_v<R>)
        return;
    else if constexpr (abi::kFloatArg<R>)
        return c->fr.f[0];
    else
        return static_cast<R>(c->r[0]);
}

// A jump (`jmp @rN`) to code that does not return to the jumper's caller with rts - an exception handler that ends
// with rte, or the next stage of the boot. Control follows it as the recompiled code does (rc_jump); the rewrite
// returns `ExitsThroughPc` afterwards, leaving pc where that code left it.
inline void jump_game(uint32_t address) { rc_jump(&g_cpu, address); }

// `jsr` exactly as the original executes it, for register-level rewrites of hand-written code (boot shims, the
// exception entry): pr = `returnAddress` (the address after the jsr and its delay slot), the callee runs on the
// registers as they are, and nothing is restored afterwards - pr keeps the return address, and r14 or any other
// register is what the callee left.
inline void jump_to_subroutine(uint32_t address, uint32_t returnAddress) {
    g_cpu.pr = returnAddress;
    rc_call(&g_cpu, address, returnAddress);
}

// Space on the game's stack, released when it goes out of scope: for locals whose address is handed to game functions.
// The depth of the original's stack is not kept: nothing depends on what earlier calls left there.
class GuestFrame {
public:
    explicit GuestFrame(uint32_t bytes) : savedSp_(g_cpu.r[15]) {
        g_cpu.r[15] = (savedSp_ - bytes) & ~3u;
        base_ = g_cpu.r[15];
    }
    ~GuestFrame() { g_cpu.r[15] = savedSp_; }
    GuestFrame(const GuestFrame&) = delete;
    GuestFrame& operator=(const GuestFrame&) = delete;
    uint32_t operator[](uint32_t offset) const { return base_ + offset; }

private:
    uint32_t savedSp_, base_;
};

// Lends a value to a callee-saved register for a scope, and restores the register afterwards. Used where the
// original holds a value in such a register across its calls and a callee reads it as a hidden input (or saves it
// where a later routine reads it).
class LentRegister {
public:
    LentRegister(uint32_t index, uint32_t value) : index_(index), saved_(g_cpu.r[index]) { g_cpu.r[index] = value; }
    ~LentRegister() { g_cpu.r[index_] = saved_; }
    LentRegister(const LentRegister&) = delete;
    LentRegister& operator=(const LentRegister&) = delete;

private:
    uint32_t index_, saved_;
};

// muls.w: signed 16 x 16 -> 32-bit product. Originals that multiply this way
// leave the product in MACL; a rewrite mirrors it so the machine state after
// the call is the same.
inline int32_t multiply_s16(uint32_t a, uint32_t b) {
    const int32_t product = static_cast<int16_t>(a) * static_cast<int16_t>(b);
    g_cpu.macl = static_cast<uint32_t>(product);
    return product;
}

// mulu.w: unsigned 16 x 16 -> 32-bit product, left in MACL as the original does.
inline uint32_t multiply_u16(uint32_t a, uint32_t b) {
    const uint32_t product = (a & 0xFFFF) * (b & 0xFFFF);
    g_cpu.macl = product;
    return product;
}

// mul.l: 32 x 32 -> low 32 bits of the product. Originals that multiply this way leave each product in MACL (they
// read it back with `sts macl`), so a rewrite does too: the last product of a call stays visible to the caller.
inline uint32_t multiply_32(uint32_t a, uint32_t b) {
    const uint32_t product = a * b;
    g_cpu.macl = product;
    return product;
}

// Some originals push MACL on entry and pop it on exit, so neither their own multiplications nor their callees'
// MACL reach their caller; constructing one of these first in a rewrite keeps that.
class SavedMacl {
public:
    SavedMacl() : macl_(g_cpu.macl) {}
    ~SavedMacl() { g_cpu.macl = macl_; }
    SavedMacl(const SavedMacl&) = delete;
    SavedMacl& operator=(const SavedMacl&) = delete;

private:
    uint32_t macl_;
};

// The callee-saved float registers fr12..fr15: originals that save them on entry and restore them on exit hide any
// change their callees make to them; constructing one of these first in a rewrite keeps that.
class SavedCalleeSavedFloats {
public:
    SavedCalleeSavedFloats() {
        for (int i = 0; i < kCount; ++i) saved_[i] = g_cpu.fr.u[kFirst + i];
    }
    ~SavedCalleeSavedFloats() {
        for (int i = 0; i < kCount; ++i) g_cpu.fr.u[kFirst + i] = saved_[i];
    }
    SavedCalleeSavedFloats(const SavedCalleeSavedFloats&) = delete;
    SavedCalleeSavedFloats& operator=(const SavedCalleeSavedFloats&) = delete;

private:
    static constexpr int kFirst = 12, kCount = 4;
    uint32_t saved_[kCount];
};

// Calls `Fn` with its arguments taken from the SH-4 registers and returns to
// the caller (pc = pr), as the original's `rts` would.
//
// A few originals (compiler helpers, hand-written library code) do not follow
// the C calling convention: they take operands in, and return results through,
// registers of their own choosing. Their rewrites take the whole register file
// (`void fn(Sh4Ctx& cpu)`) and name the registers they use locally.
// The return type of a register-level rewrite whose original leaves through pc rather than returning to pr: it ends
// with an exception return (rte: pc = spc) or jumps on to code that does (jump_game). The rewrite sets pc itself (or
// the code it jumped to did) and call_native leaves it alone. The checker compares every register, pc included.
struct ExitsThroughPc {};

template <auto Fn>
void call_native(Sh4Ctx* c) {
    if constexpr (std::is_same_v<decltype(Fn), ExitsThroughPc (*)(Sh4Ctx&)>) {
        Fn(*c);
        return;
    } else if constexpr (std::is_invocable_v<decltype(Fn), Sh4Ctx&>)
        Fn(*c);
    else
        abi::invoke(Fn, c, std::make_index_sequence<abi::arity(Fn)>{});
    c->pc = c->pr;
}

// Where a function returns its result. `AllRegisters` is for the register-level
// rewrites above: with no convention to rely on, every register is a result.
// `Never` is for a function that does not return at all (the game's main loop).
enum class ResultRegister { None, R0, FR0, AllRegisters, Never };

constexpr ResultRegister result_register(void (*)(Sh4Ctx&)) { return ResultRegister::AllRegisters; }

// The return type of a register-level rewrite that never returns (`NeverReturns main_loop(Sh4Ctx&)`). Such a rewrite
// cannot be checked against its original, which would never give control back; the oracle run covers it.
struct NeverReturns {
    NeverReturns() = delete;
};

constexpr ResultRegister result_register(NeverReturns (*)(Sh4Ctx&)) { return ResultRegister::Never; }
constexpr ResultRegister result_register(ExitsThroughPc (*)(Sh4Ctx&)) { return ResultRegister::AllRegisters; }

template <typename R, typename... A>
constexpr ResultRegister result_register(R (*)(A...)) {
    if constexpr (std::is_void_v<R>)
        return ResultRegister::None;
    else if constexpr (abi::kFloatArg<R>)
        return ResultRegister::FR0;
    else
        return ResultRegister::R0;
}

// How many bytes of arguments a function's caller leaves on the stack for it.
constexpr uint32_t argument_stack_bytes(void (*)(Sh4Ctx&)) { return 0; }
constexpr uint32_t argument_stack_bytes(NeverReturns (*)(Sh4Ctx&)) { return 0; }
constexpr uint32_t argument_stack_bytes(ExitsThroughPc (*)(Sh4Ctx&)) { return 0; }
template <typename R, typename... A>
constexpr uint32_t argument_stack_bytes(R (*)(A...)) {
    return abi::kStackBytes<A...>;
}

// Runs a rewrite in place of its original (and, when checking, compares them).
void run_rewrite(Sh4Ctx* c, uint32_t address, RcFunc rewrite, const char* name, ResultRegister result,
                 uint32_t argumentBytes);

// Set during start-up (rewrite_check.cpp) when neither VS2_CHECK_REWRITES nor VS2_DISABLE_REWRITES asks for
// anything: every rewrite then simply runs in place of its original, so the call does that inline instead of going
// through run_rewrite. It reads false until then, which takes the full path - always correct.
extern bool g_rewritesRunDirectly;

// Tells the checker that `bytes` at `address` (RAM, a store queue or the TA's FIFO) have no defined value: the original copied there
// words of its stack that it never wrote. A check does not compare them.
void note_undefined(uint32_t address, uint32_t bytes);
inline void undefined_value(uint32_t address, uint32_t bytes) {
    if (!g_rewritesRunDirectly) note_undefined(address, bytes);
}

// VS2_BALL_JUMP: which rewrites changed the watched guest bytes this frame (see rewrite_check.cpp).
struct BallWatch {
    static constexpr uint32_t kMaxSize = 256, kMaxNotes = 64;
    uint32_t base = 0, size = 0;
    struct Note { const char* name; uint32_t offset, pr; };
    Note notes[kMaxNotes];
    uint32_t count = 0, dropped = 0;
    void note(const char* name, uint32_t offset, uint32_t pr) {
        if (count < kMaxNotes) notes[count++] = {name, offset, pr}; else ++dropped;
    }
};
extern BallWatch g_ballWatch;

// The body of every bound function: the interrupt safe point the original starts with, then the rewrite.
template <auto native>
inline void dispatch_rewrite(Sh4Ctx* c, uint32_t address, const char* name) {
    if (__builtin_expect(g_rewritesRunDirectly, 1)) {
        RC_CHECK(c, address);
        call_native<native>(c);
        return;
    }
    run_rewrite(c, address, call_native<native>, name, result_register(native), argument_stack_bytes(native));
}

// The body of a function bound with VS2_DEVICE_FUNCTION.
template <auto native>
inline void dispatch_device(Sh4Ctx* c, uint32_t address) {
    RC_CHECK(c, address);
    call_native<native>(c);
}

// A game function by name: `call::hud_draw_text(...)` runs the native function `Fn` that is bound to `Address`, with
// typed arguments and result. The functions.h of each part of the game lists its own. A `ContextPointer` parameter is
// not an argument: the callee gets the caller's context.
//
// The call is a plain C++ call: nothing passes through the SH-4 registers or its stack, except the context (r14). It
// keeps the safe point every function starts with: when an interrupt is waiting there, or a checker wants to see the
// call, it goes through the address (call_game). Built with VS2_POISON_REGISTERS, the registers hold garbage around
// every call.
template <uint32_t Address, auto Fn>
struct GameFunction;
template <uint32_t Address, typename R, typename... P, R (*Fn)(P...)>
struct GameFunction<Address, Fn> {
    static constexpr uint32_t address = Address;

    template <typename... A>
    R operator()(A&&... args) const {
        static_assert(matches<A...>(), "arguments of another number or kind (integer / float) than the parameters");
        if (__builtin_expect(!runs_directly(), 0))
            return through_address(std::index_sequence_for<A...>{}, static_cast<A&&>(args)...);
        return direct(std::index_sequence_for<P...>{}, std::tuple<A&&...>(static_cast<A&&>(args)...));
    }

    // As the last thing a function does: the callee returns to the caller's caller (see tail_call_game).
    template <typename... A>
    R tail(A&&... args) const {
        static_assert(matches<A...>(), "arguments of another number or kind (integer / float) than the parameters");
        if (__builtin_expect(!runs_directly(), 0))
            return tail_through_address(std::index_sequence_for<A...>{}, static_cast<A&&>(args)...);
        return direct(std::index_sequence_for<P...>{}, std::tuple<A&&...>(static_cast<A&&>(args)...));
    }

private:
#ifdef VS2_POISON_REGISTERS
    // A build that finds code still reading arguments or results through the registers: they hold garbage around
    // every direct call.
    struct Poison {
        Poison() {
            for (int i = 0; i < 8; ++i) g_cpu.r[i] = 0xDEAD0000u + i;
            for (int i = 0; i < 12; ++i) g_cpu.fr.u[i] = 0x7F7F0000u + i;
        }
    };
#endif
    static bool runs_directly() {
        return g_rewritesRunDirectly && !(g_cpu.pendingIrq | (g_cpu.cycles >= g_rcNextEvent));
    }
    template <size_t... W, typename... A>
    static R direct(std::index_sequence<W...>, const std::tuple<A...>& given) {
#ifdef VS2_POISON_REGISTERS
        const Poison before;
        const WrittenBack<A...> writtenBack{given};
        if constexpr (std::is_void_v<R>) {
            Fn(parameter<W>(given)...);
            const Poison after;
        } else {
            const R value = Fn(parameter<W>(given)...);
            const Poison after;
            return value;
        }
#else
        const WrittenBack<A...> writtenBack{given};
        return Fn(parameter<W>(given)...);
#endif
    }
    // Ends the call for its guest_ref arguments: the rest of the caller's expression may read that memory.
    template <typename... A>
    struct WrittenBack {
        const std::tuple<A...>& given;
        ~WrittenBack() {
            std::apply([](auto&... argument) { (write_back(argument), ...); }, given);
        }
        template <typename T>
        static void write_back(T&) {}
        template <typename T>
        static void write_back(guest_ref<T>& argument) {
            argument.write_back();
        }
    };
    template <size_t W, typename... A>
    static std::tuple_element_t<W, std::tuple<P...>> parameter(const std::tuple<A...>& given) {
        using T = std::tuple_element_t<W, std::tuple<P...>>;
        if constexpr (std::is_same_v<T, ContextPointer>) {
            return ContextPointer{g_cpu.r[14]};
        } else {
            constexpr size_t index = [] {
                size_t g = 0;
                while (parameter_index(g) != W) ++g;
                return g;
            }();
            return static_cast<T>(std::get<index>(given));
        }
    }

    // The parameter that argument `g` is for: the context takes no argument.
    static constexpr size_t parameter_index(size_t g) {
        constexpr bool context[] = {std::is_same_v<P, ContextPointer>..., false};
        for (size_t w = 0; w < sizeof...(P); ++w)
            if (!context[w] && g-- == 0) return w;
        return sizeof...(P);
    }
    template <size_t G>
    using ParameterFor = std::tuple_element_t<parameter_index(G), std::tuple<P...>>;

    // Argument G for a call through the address: a `T&` parameter gets the address of a copy on the game's stack.
    template <size_t G, typename A>
    static decltype(auto) lend(A& argument) {
        using T = ParameterFor<G>;
        if constexpr (!std::is_reference_v<T>)
            return A(argument);
        else if constexpr (std::is_same_v<A, std::remove_reference_t<T>>)
            return abi::OnStack<A>(argument);
        else
            return argument.address();   // a guest_ref
    }
    template <typename T>
    static T value_of(const T& argument) {
        return argument;
    }
    template <typename T>
    static uint32_t value_of(const abi::OnStack<T>& argument) {
        return argument.address();
    }
    template <size_t... G, typename... A>
    static R through_address(std::index_sequence<G...>, A&&... args) {
        return call_game<R>(Address, value_of(lend<G>(args))...);
    }
    template <size_t... G, typename... A>
    static R tail_through_address(std::index_sequence<G...>, A&&... args) {
        return tail_call_game<R>(Address, value_of(lend<G>(args))...);
    }

    template <size_t G, typename A>
    static constexpr bool fits() {
        using T = ParameterFor<G>;
        using Given = std::remove_cv_t<std::remove_reference_t<A>>;
        if constexpr (std::is_reference_v<T>) {
            using Value = std::remove_reference_t<T>;
            return std::is_same_v<A, Value&> || std::is_same_v<Given, guest_ref<Value>>;
        } else {
            return abi::kArgClass<Given> == abi::kArgClass<T>;
        }
    }
    template <typename... A, size_t... G>
    static constexpr bool all_fit(std::index_sequence<G...>) {
        return (fits<G, A>() && ... && true);
    }
    template <typename... A>
    static constexpr bool matches() {
        if constexpr (sizeof...(A) != sizeof...(P) - (std::is_same_v<P, ContextPointer> + ... + 0))
            return false;
        else
            return all_fit<A...>(std::index_sequence_for<A...>{});
    }
};

}  // namespace vs2::game

#define VS2_GAME_FUNCTION(address, symbol, native)                                                                     \
    namespace vs2 {                                                                                                    \
    void symbol(Sh4Ctx* c) { ::vs2::game::dispatch_rewrite<native>(c, address, #symbol); }                             \
    VS2_NATIVE_ENTRY(address, symbol)                                                                                  \
    }

// Binds a function that takes the place of an original driving hardware the host does not have (the controller bus). It
// keeps its state outside the game's memory and is never compared with the original.
#define VS2_DEVICE_FUNCTION(address, symbol, native)                                                                   \
    namespace vs2 {                                                                                                    \
    void symbol(Sh4Ctx* c) { ::vs2::game::dispatch_device<native>(c, address); }                                       \
    VS2_NATIVE_ENTRY(address, symbol)                                                                                  \
    }
