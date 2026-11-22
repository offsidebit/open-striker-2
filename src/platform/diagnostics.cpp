// Development measurements of the frontend: CPU per frame over frame windows
// (VS2_BENCH), per-frame timing log (VS2_FRAMETIMES) and a sampling profiler of
// host program counters (VS2_PROFILE, symbolised by tools/prof_report.py).
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include "dc.h"
#include "frontend.h"

namespace vs2 {
namespace {
uintptr_t g_profBuf[1 << 20];
volatile size_t g_profN = 0;
void prof_sig(int, siginfo_t*, void* uc) {
    if (g_profN < (1 << 20)) g_profBuf[g_profN++] = (uintptr_t)((ucontext_t*)uc)->uc_mcontext.gregs[REG_RIP];
}
}  // namespace

void profiler_start() {
    struct sigaction sa{};
    sa.sa_sigaction = prof_sig;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    itimerval tv{{0, 1000}, {0, 1000}};
    setitimer(ITIMER_PROF, &tv, nullptr);
}
void profiler_dump() {
    const char* p = getenv("VS2_PROFILE");
    if (!p) return;
    itimerval tv{};
    setitimer(ITIMER_PROF, &tv, nullptr);
    FILE* f = fopen(p, "w");
    if (!f) return;
    // record the load bias so samples can be matched against `nm` output
    fprintf(f, "base %lx\n", (unsigned long)(uintptr_t)&profiler_start);
    for (size_t i = 0; i < g_profN; ++i) fprintf(f, "%lx\n", (unsigned long)g_profBuf[i]);
    fclose(f);
}

void bench_frame() {
    if (const char* b = getenv("VS2_BENCH")) {        // "from:to,..." - CPU and wall ms per frame per window
        struct Win {
            uint64_t from, to;
            timespec c0, t0;
            std::chrono::steady_clock::time_point w0;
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
                std::fprintf(stderr,
                             "[bench] frames %llu-%llu: main thread %.3f ms/frame, process cpu %.3f, wall %.3f\n",
                             (unsigned long long)w.from, (unsigned long long)w.to, main / (w.to - w.from),
                             cpu / (w.to - w.from), wall / (w.to - w.from));
            }
        }
    }
}

void frametimes_frame(std::chrono::steady_clock::time_point swapStart) {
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
