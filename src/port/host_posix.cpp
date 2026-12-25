// host.h for Linux and macOS.
#ifndef _WIN32
#include "host.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

namespace vs2::host {

const char* const kNullDevice = "/dev/null";
const char* const kProgramSuffix = "";

std::string data_dir() {
    if (const char* folder = getenv("XDG_DATA_HOME")) return std::string(folder) + "/vs2-native";
    const char* home = getenv("HOME");
#ifdef __APPLE__
    return std::string(home ? home : ".") + "/Library/Application Support/vs2-native";
#else
    return std::string(home ? home : ".") + "/.local/share/vs2-native";
#endif
}

void set_environment(const char* name, const char* value) { setenv(name, value, 1); }

const uint8_t* map_file(const std::string& path, size_t& size) {
    const int file = ::open(path.c_str(), O_RDONLY);
    if (file < 0) return nullptr;
    struct stat status;
    void* data = MAP_FAILED;
    if (fstat(file, &status) == 0 && status.st_size > 0) {
        size = static_cast<size_t>(status.st_size);
        data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0);
    }
    ::close(file);
    return data == MAP_FAILED ? nullptr : static_cast<const uint8_t*>(data);
}

void expect_random_reads(const uint8_t* file, size_t size) {
    void* const pages = const_cast<uint8_t*>(file);
    madvise(pages, size, MADV_DONTNEED);
    madvise(pages, size, MADV_RANDOM);
}

void* reserve_memory(size_t bytes, size_t alignment) {
#ifdef MAP_NORESERVE
    constexpr int kFlags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#else
    constexpr int kFlags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    void* const area = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, kFlags, -1, 0);
    if (area == MAP_FAILED) return nullptr;
    void* const start = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(area) + alignment - 1) & ~(alignment - 1));
#ifdef MADV_HUGEPAGE
    madvise(start, bytes, MADV_HUGEPAGE);
#endif
    return start;
}

void lower_thread_priority() {
#if defined(__linux__)
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);
#elif defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
}

int run_program(const std::vector<std::string>& arguments) {
    std::vector<char*> argv;
    for (const std::string& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);
    const pid_t child = fork();
    if (child == 0) {
        execv(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// ---------------------------------------------------------------------------
// Contexts. vs2_switch_stack saves what a call preserves, with the floating-point control register, on the current
// stack, stores that stack's pointer in *from and continues with the stack `to` was saved with. swapcontext does the
// same with two system calls for a signal mask the game never changes, and macOS has no working one.
extern "C" void vs2_switch_stack(void** from, void* to);

#ifdef __APPLE__
#define VS2_FUNCTION_START ".globl _vs2_switch_stack\n.p2align 4\n_vs2_switch_stack:\n"
#else
#define VS2_FUNCTION_START ".globl vs2_switch_stack\n.type vs2_switch_stack, %function\n.p2align 4\nvs2_switch_stack:\n"
#endif

namespace {
constexpr size_t kStackBytes = 1u << 20;
}

#if defined(__x86_64__)
asm(".text\n" VS2_FUNCTION_START R"(
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $8, %rsp
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq $8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
)");

namespace {
// A stack that looks as if it was saved just before `entry` starts.
void* initial_stack(void* stack, void (*entry)()) {
    uint64_t* top = reinterpret_cast<uint64_t*>(static_cast<char*>(stack) + kStackBytes);
    *--top = 0;                                      // entry's own return address: it never returns
    *--top = reinterpret_cast<uint64_t>(entry);
    for (int i = 0; i < 6; ++i) *--top = 0;          // rbp, rbx, r12..r15
    uint32_t control[2] = {};
    asm("stmxcsr %0\n\tfnstcw %1" : "=m"(control[0]), "=m"(control[1]));
    std::memcpy(--top, control, sizeof control);
    return top;
}
}  // namespace
#elif defined(__aarch64__)
asm(".text\n" VS2_FUNCTION_START R"(
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mrs x9, fpcr
    str x9, [sp, #160]
    mov x9, sp
    str x9, [x0]
    mov sp, x1
    ldr x9, [sp, #160]
    msr fpcr, x9
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #176
    ret
)");

namespace {
// A stack that looks as if it was saved just before `entry` starts.
void* initial_stack(void* stack, void (*entry)()) {
    uint64_t* const saved = reinterpret_cast<uint64_t*>(static_cast<char*>(stack) + kStackBytes - 176);
    std::memset(saved, 0, 176);
    saved[11] = reinterpret_cast<uint64_t>(entry);   // x30: where vs2_switch_stack returns to
    asm("mrs %0, fpcr" : "=r"(saved[20]));
    return saved;
}
}  // namespace
#else
#error "host_posix.cpp: write vs2_switch_stack for this processor"
#endif

void create_context(Context& context, void (*entry)()) {
    context.stack = mmap(nullptr, kStackBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (context.stack == MAP_FAILED) std::abort();
    context.saved = initial_stack(context.stack, entry);
}

void destroy_context(Context& context) {
    munmap(context.stack, kStackBytes);
    context = {};
}

void switch_context(Context& from, Context& to) { vs2_switch_stack(&from.saved, to.saved); }

}  // namespace vs2::host
#endif
