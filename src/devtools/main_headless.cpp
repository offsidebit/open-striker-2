// Headless runner: boots the game on the reference interpreter and reports
// progress (frames, renders, unhandled hardware) without opening a window.
#include <cstdlib>
#include <cstring>
#include <string>
#include "dc.h"
#include "ta.h"

namespace vs2 {
bool boot_from_disc(const std::string& discPath, uint32_t* entry);
uint64_t interp_run(uint64_t maxInstr);
uint64_t g_renders = 0;
void pvr_start_render() { ++g_renders; }
void ta_stream_open(uint32_t) {}
void ta_stream_block(uint32_t, const uint8_t*) {}
void ta_stream_native_sprite(uint32_t, const TaSprite&) {}
void ta_stream_native_vertex(uint32_t, const TaVertex&) {}
void ta_stream_native_header(uint32_t, const TaHeader&) {}
void ta_stream_native_triangle(uint32_t, const TaTriangle&) {}
void ta_stream_native_vertex64(uint32_t, const TaVertex64&) {}
void ta_stream_native_sprite_vertex(uint32_t, const TaSprite&) {}
void ta_stream_native_end_of_list(uint32_t) {}
void frontend_vblank() {
    if (g_logLevel >= 1 && (g_frames % 60) == 0)
        std::fprintf(stderr, "[frame %llu] renders=%llu pc=%08x cycles=%llu\n", (unsigned long long)g_frames,
                     (unsigned long long)g_renders, g_cpu.pc, (unsigned long long)g_cpu.cycles);
}
}  // namespace vs2

using namespace vs2;
#include <map>
#include <tuple>
#include <string>
#include <vector>
#include <algorithm>
namespace vs2 {
void aica_shutdown();
extern void (*g_interpHook)(Sh4Ctx*, uint32_t pc);
const char* mn_name(uint16_t op);
}  // namespace vs2
static std::map<uint32_t, uint64_t> g_prof;
static uint64_t g_profTick = 0;
static std::vector<uint32_t> g_breaks;
namespace vs2 {
extern void (*g_flowHook)(char, uint32_t, uint32_t);
}
#include <set>
static std::set<std::tuple<char, uint32_t, uint32_t>> g_flow;
static void flow_hook(char k, uint32_t site, uint32_t tgt) { g_flow.insert({k, site & 0x1FFFFFFF, tgt & 0x1FFFFFFF}); }
static bool g_doProf = false;
static void flow_hook(char k, uint32_t site, uint32_t tgt);
static void prof_hook(Sh4Ctx* c, uint32_t pc) {
    // task creation (sched, entry, stack, size): the entry is reached by longjmp
    if ((pc & 0x1FFFFFFF) == 0x0C0437B6 && g_flowHook) g_flowHook('C', 0x0C0437B6, c->r[5]);
    if (g_doProf && (++g_profTick & 1023) == 0) ++g_prof[pc & 0x1FFFFFFF];
    for (uint32_t b : g_breaks)
        if ((pc & 0x1FFFFFFF) == b) {
            std::fprintf(stderr, "[brk %08x] r0=%08x r4=%08x r5=%08x r6=%08x r7=%08x pr=%08x r15=%08x\n", pc, c->r[0],
                         c->r[4], c->r[5], c->r[6], c->r[7], c->pr, c->r[15]);
        }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <disc.cdi> [million-instructions] [loglevel]\n", argv[0]);
        return 1;
    }
    uint64_t steps = argc > 2 ? std::strtoull(argv[2], nullptr, 10) * 1000000ull : 1000000000ull;
    if (argc > 3) g_logLevel = std::atoi(argv[3]);
    uint32_t entry;
    if (!boot_from_disc(argv[1], &entry)) return 1;
    g_doProf = getenv("VS2_PROF") != nullptr;
    if (const char* b = getenv("VS2_BREAK")) {
        for (const char* q = b; *q;) {
            char* e;
            g_breaks.push_back((uint32_t)std::strtoul(q, &e, 16) & 0x1FFFFFFF);
            q = *e ? e + 1 : e;
        }
    }
    if (g_doProf || !g_breaks.empty()) g_interpHook = prof_hook;
    const char* traceOut = getenv("VS2_TRACE_OUT");
    if (traceOut) {
        g_flowHook = flow_hook;
        g_interpHook = prof_hook;
    }
    interp_run(steps);
    if (traceOut) {
        FILE* f = fopen(traceOut, "w");
        for (auto& [k, s, t] : g_flow) fprintf(f, "%c %08x %08x\n", k, s, t);
        fclose(f);
        std::string ram = std::string(traceOut) + ".sysram";
        f = fopen(ram.c_str(), "wb");
        fwrite(g_ram, 1, 0x20000, f);
        fclose(f);
        std::fprintf(stderr, "trace: %zu flow edges -> %s\n", g_flow.size(), traceOut);
    }
    if (!g_prof.empty()) {
        std::vector<std::pair<uint64_t, uint32_t>> v;
        for (auto& [pc, n] : g_prof) v.push_back({n, pc});
        std::sort(v.rbegin(), v.rend());
        for (size_t i = 0; i < v.size() && i < 40; ++i)
            std::fprintf(stderr, "  prof %08x %6llu\n", v[i].second, (unsigned long long)v[i].first);
    }
    std::fprintf(stderr, "stopped: pc=%08x cycles=%llu frames=%llu renders=%llu\n", g_cpu.pc,
                 (unsigned long long)g_cpu.cycles, (unsigned long long)g_frames, (unsigned long long)g_renders);
    print_unhandled();
    vs2::aica_shutdown();
    return 0;
}
