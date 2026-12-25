// Development measurements of the frontend: CPU per frame over frame windows
// (VS2_BENCH), per-frame timing logs (VS2_FRAMETIMES, VS2_CPU_TIMES) and a sampling profiler of
// host program counters (VS2_PROFILE, symbolised by tools/prof_report.py).
#if defined(__linux__) && defined(__x86_64__)
#define VS2_HAS_PROFILER
#include <dirent.h>
#include <signal.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iterator>
#include <vector>

#include "dc.h"
#include "frontend.h"
#include "renderer.h"

namespace vs2 {
#ifdef VS2_HAS_PROFILER
namespace {
// Samples of each thread's CPU time (in practice one per scheduler tick): the program counter and the thread.
struct ProfileSample {
    uintptr_t pc;
    uintptr_t top;   // the word on top of the stack: the caller, in a leaf function such as memcpy
    int thread;
};
ProfileSample g_profile[1 << 18];
std::atomic<uint32_t> g_profileCount{0};
std::vector<timer_t> g_profileTimers;
void prof_sig(int, siginfo_t*, void* uc) {
    const uint32_t i = g_profileCount.fetch_add(1, std::memory_order_relaxed);
    if (i >= std::size(g_profile)) return;
    const auto& registers = ((ucontext_t*)uc)->uc_mcontext.gregs;
    g_profile[i] = {(uintptr_t)registers[REG_RIP], *(const uintptr_t*)registers[REG_RSP], (int)syscall(SYS_gettid)};
}
}  // namespace

void profiler_start() {
    struct sigaction sa{};
    sa.sa_sigaction = prof_sig;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    // One timer per thread on its own CPU clock, its signal sent to that thread: a process-wide timer would interrupt
    // the main thread for the time the others spend.
    DIR* tasks = opendir("/proc/self/task");
    if (!tasks) return;
    while (const dirent* entry = readdir(tasks)) {
        const int tid = atoi(entry->d_name);
        if (tid <= 0) continue;
        // The kernel's id for a thread's CPU clock.
        const clockid_t clock = static_cast<clockid_t>((~static_cast<unsigned>(tid) << 3) | 6);
        sigevent event{};
        event.sigev_notify = SIGEV_THREAD_ID;
        event.sigev_signo = SIGPROF;
        event._sigev_un._tid = tid;
        timer_t timer;
        const itimerspec every{{0, 1000000}, {0, 1000000}};
        if (timer_create(clock, &event, &timer) == 0) {
            timer_settime(timer, 0, &every, nullptr);
            g_profileTimers.push_back(timer);
        }
    }
    closedir(tasks);
}
// The file (tools/prof_report.py, tools/prof_hot.py): where the program is loaded, the main thread, the executable
// mappings (to name the library of a sample outside the program), then the samples.
void profiler_dump() {
    const char* p = getenv("VS2_PROFILE");
    if (!p) return;
    for (const timer_t timer : g_profileTimers) timer_delete(timer);
    FILE* f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "base %lx\nmain %d\n", (unsigned long)(uintptr_t)&profiler_start, (int)getpid());
    if (FILE* maps = fopen("/proc/self/maps", "r")) {
        char line[1024], flags[8], path[1024];
        unsigned long from, to, offset;
        while (fgets(line, sizeof line, maps)) {
            path[0] = 0;
            if (sscanf(line, "%lx-%lx %7s %lx %*s %*s %1023[^\n]", &from, &to, flags, &offset, path) >= 4 &&
                flags[2] == 'x')
                fprintf(f, "map %lx %lx %lx %s\n", from, to, offset, path[0] ? path : "-");
        }
        fclose(maps);
    }
    if (DIR* tasks = opendir("/proc/self/task")) {
        while (const dirent* entry = readdir(tasks)) {
            const int tid = atoi(entry->d_name);
            if (tid <= 0) continue;
            char path[64], name[64] = "?";
            unsigned long long ns = 0;
            snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
            if (FILE* comm = fopen(path, "r")) {
                if (fscanf(comm, "%63[^\n]", name) != 1) name[0] = 0;
                fclose(comm);
            }
            snprintf(path, sizeof path, "/proc/self/task/%d/schedstat", tid);
            if (FILE* stat = fopen(path, "r")) {
                if (fscanf(stat, "%llu", &ns) != 1) ns = 0;
                fclose(stat);
            }
            fprintf(f, "thread %d %.3f %s\n", tid, ns / 1e9, name);
        }
        closedir(tasks);
    }
    const uint32_t n = std::min<uint32_t>(g_profileCount, (uint32_t)std::size(g_profile));
    for (uint32_t i = 0; i < n; ++i)
        fprintf(f, "%lx %d %lx\n", (unsigned long)g_profile[i].pc, g_profile[i].thread, (unsigned long)g_profile[i].top);
    fclose(f);
}
#else
void profiler_start() { std::fprintf(stderr, "VS2_PROFILE: only on Linux with an x86-64 processor\n"); }
void profiler_dump() {}
#endif

void bench_frame() {
    static const char* const profileFrom = getenv("VS2_PROFILE") ? getenv("VS2_PROFILE_FROM") : nullptr;
    if (profileFrom && g_frames == strtoull(profileFrom, nullptr, 10)) profiler_start();
    if (const char* b = getenv("VS2_BENCH")) {        // "from:to,..." - CPU and wall ms per frame per window
        struct Win {
            uint64_t from, to;
            timespec c0, t0;
            std::chrono::steady_clock::time_point w0;
            double gpu0;
        };
        static std::vector<Win> wins = [b] {
            std::vector<Win> v;
            for (const char* q = b; *q;) {
                char* e;
                Win w{};
                w.from = strtoull(q, &e, 10);
                if (*e != ':') break;
                w.to = strtoull(e + 1, &e, 10);
                v.push_back(w);
                q = *e ? e + 1 : e;
            }
            return v;
        }();
        for (Win& w : wins) {
            if (g_frames == w.from) {
                w.gpu0 = render::g_gpuMs;
                clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &w.c0);
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &w.t0);
                w.w0 = std::chrono::steady_clock::now();
            }
            if (g_frames == w.to && w.to > w.from) {
                timespec c1, t1;
                clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1);
                const double cpu = (c1.tv_sec - w.c0.tv_sec) * 1e3 + (c1.tv_nsec - w.c0.tv_nsec) / 1e6;
                const double main = (t1.tv_sec - w.t0.tv_sec) * 1e3 + (t1.tv_nsec - w.t0.tv_nsec) / 1e6;
                const double wall =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w.w0).count();
                char gpu[32] = "";
                if (render::g_gpuMs > 0)   // VS2_GPU_TIME
                    std::snprintf(gpu, sizeof gpu, ", gpu %.3f", (render::g_gpuMs - w.gpu0) / (w.to - w.from));
                std::fprintf(stderr,
                             "[bench] frames %llu-%llu: main thread %.3f ms/frame, process cpu %.3f, wall %.3f%s\n",
                             (unsigned long long)w.from, (unsigned long long)w.to, main / (w.to - w.from),
                             cpu / (w.to - w.from), wall / (w.to - w.from), gpu);
            }
        }
    }
}

void frametimes_frame(std::chrono::steady_clock::time_point swapStart) {
    if (const char* path = getenv("VS2_CPU_TIMES")) {   // "frame main process" for each frame: CPU time so far (us)
        static FILE* const out = std::fopen(path, "w");
        timespec thread, process;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &thread);
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &process);
        const auto us = [](const timespec& t) { return t.tv_sec * 1e6 + t.tv_nsec / 1e3; };
        if (out) std::fprintf(out, "%llu %.1f %.1f\n", (unsigned long long)g_frames, us(thread), us(process));
    }
    if (const char* pl = getenv("VS2_FRAMETIMES")) {   // present-to-present intervals, one per line (us)
        static FILE* ft = fopen(pl, "w");
        static auto tp = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        static uint64_t lastUp = 0;
        static uint64_t lastGd = 0;
        static uint64_t lastR = 0;
        if (ft)
            fprintf(ft, "%lld %lld %llu %llu %llu\n",
                    (long long)std::chrono::duration_cast<std::chrono::microseconds>(now - tp).count(),
                    (long long)std::chrono::duration_cast<std::chrono::microseconds>(swapStart - tp).count(),
                    (unsigned long long)(g_texUploads - lastUp), (unsigned long long)(g_bench_gdReads - lastGd),
                    (unsigned long long)(g_renderUs - lastR));
        lastUp = g_texUploads;
        lastGd = g_bench_gdReads;
        lastR = g_renderUs;
        tp = now;
    }
}

}  // namespace vs2
