// SDL2 + OpenGL frontend: window, input, frame pacing, screenshots.
#include <ctime>
#include <SDL2/SDL.h>
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
void prof_dump();   // sampling profiler (defined below, global namespace)
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "dc.h"
#include "gl.h"

namespace vs2gl {
#define VS2_DEF(T, N) T N = nullptr;
VS2_GL_FUNCS(VS2_DEF)
#undef VS2_DEF
bool load(void* (*getProc)(const char*)) {
    bool ok = true;
#define VS2_LOAD(T, N) N = (T)getProc(#N); if (!N) { std::fprintf(stderr, "GL: missing %s\n", #N); ok = false; }
    VS2_GL_FUNCS(VS2_LOAD)
#undef VS2_LOAD
    return ok;
}
}  // namespace vs2gl
using namespace vs2gl;

namespace vs2 {
bool boot_from_disc(const std::string& discPath, uint32_t* entry);
uint64_t interp_run(uint64_t maxInstr);
void renderer_init();
GLuint renderer_fbo();
void renderer_read_pixels(std::vector<uint8_t>& rgb, int& w, int& h);
extern int g_renderW, g_renderH, g_msaa;
extern bool g_widescreen;
extern float g_wideVisW;
extern bool g_aniso;
extern uint64_t g_renderedFrames;
extern uint32_t g_lastDrawnTris;
extern uint32_t g_padButtons;
extern uint8_t g_padAxis[2], g_padTrig[2];
extern std::string g_vmuPath;
extern int g_language;
void vmu_flush();
uint32_t card_autopilot_buttons();
void texture_pack_init(const std::string& pack, bool dump);
void audio_pull(int16_t* out, int frames);
void audio_flush();
static bool g_audioOpen = false;
void aica_shutdown();

static SDL_Window* g_win = nullptr;
static SDL_GameController* g_pad = nullptr;
static std::set<uint64_t> g_shotFrames;
static std::string g_shotDir = ".";
static bool g_unthrottled = false;
static uint64_t g_quitAtFrame = 0;
static auto g_lastPresent = std::chrono::steady_clock::now();
static bool g_vsyncPacing = false;   // swap waits for a ~60 Hz refresh
static uint32_t g_keyButtons = 0, g_padBtnBits = 0;

// --- PNG writer (stored deflate blocks; no external dependency) -----------
static uint32_t crc_table[256];
static void crc_init() { for (uint32_t n = 0; n < 256; ++n) { uint32_t c = n; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_table[n] = c; } }
static uint32_t crc(const uint8_t* b, size_t n, uint32_t c = 0xFFFFFFFFu) { for (size_t i = 0; i < n; ++i) c = crc_table[(c ^ b[i]) & 0xFF] ^ (c >> 8); return c; }
static void be32(std::vector<uint8_t>& v, uint32_t x) { v.push_back(x >> 24); v.push_back(x >> 16); v.push_back(x >> 8); v.push_back(x); }
static void chunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> c; be32(c, (uint32_t)data.size()); c.insert(c.end(), type, type + 4); c.insert(c.end(), data.begin(), data.end());
    uint32_t cr = crc(c.data() + 4, c.size() - 4) ^ 0xFFFFFFFFu; be32(c, cr);
    fwrite(c.data(), 1, c.size(), f);
}
void write_png(const std::string& path, const std::vector<uint8_t>& rgb, int w, int h) {
    static bool init = false; if (!init) { crc_init(); init = true; }
    std::vector<uint8_t> raw; raw.reserve((size_t)(w * 3 + 1) * h);
    for (int y = h - 1; y >= 0; --y) { raw.push_back(0); raw.insert(raw.end(), &rgb[(size_t)y * w * 3], &rgb[(size_t)y * w * 3] + w * 3); }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t x : raw) { a = (a + x) % 65521; b = (b + a) % 65521; }
    for (size_t i = 0; i < raw.size(); i += 65535) {
        size_t n = std::min<size_t>(65535, raw.size() - i);
        z.push_back(i + n == raw.size() ? 1 : 0);
        z.push_back(n & 0xFF); z.push_back(n >> 8); z.push_back(~n & 0xFF); z.push_back((~n >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + i, raw.begin() + i + n);
    }
    be32(z, (b << 16) | a);
    FILE* f = fopen(path.c_str(), "wb"); if (!f) return;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10}; fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ihdr; be32(ihdr, w); be32(ihdr, h); ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk(f, "IHDR", ihdr); chunk(f, "IDAT", z); chunk(f, "IEND", {});
    fclose(f);
}

// --- input ------------------------------------------------------------------
enum { B_C = 0, B_B = 1, B_A = 2, B_START = 3, B_UP = 4, B_DOWN = 5, B_LEFT = 6, B_RIGHT = 7, B_Z = 8, B_Y = 9, B_X = 10, B_D = 11 };
static int key_bit(SDL_Keycode k) {
    switch (k) {
    case SDLK_UP: return B_UP; case SDLK_DOWN: return B_DOWN; case SDLK_LEFT: return B_LEFT; case SDLK_RIGHT: return B_RIGHT;
    case SDLK_z: return B_A; case SDLK_x: return B_B; case SDLK_a: return B_X; case SDLK_s: return B_Y;
    case SDLK_RETURN: return B_START; case SDLK_c: return B_C; case SDLK_d: return B_Z;
    }
    return -1;
}
static void update_pad() {
    // Deterministic runs (VS2_FAST: benchmarks, the oracle, the rewrite checker)
    // take only scripted input: a controller left connected to the machine must
    // not leak into them.
    static const bool hostInput = getenv("VS2_FAST") == nullptr;
    uint32_t pressed = hostInput ? (g_keyButtons | g_padBtnBits) : 0;
    uint8_t lt = 0, rt = 0;
    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    if (hostInput && ks[SDL_SCANCODE_Q]) lt = 255;
    if (hostInput && ks[SDL_SCANCODE_W]) rt = 255;
    int ax = 0x80, ay = 0x80;
    if (g_pad && hostInput) {
        auto btn = [&](SDL_GameControllerButton b, int bit) { if (SDL_GameControllerGetButton(g_pad, b)) pressed |= 1u << bit; };
        btn(SDL_CONTROLLER_BUTTON_A, B_A); btn(SDL_CONTROLLER_BUTTON_B, B_B); btn(SDL_CONTROLLER_BUTTON_X, B_X);
        btn(SDL_CONTROLLER_BUTTON_Y, B_Y); btn(SDL_CONTROLLER_BUTTON_START, B_START);
        btn(SDL_CONTROLLER_BUTTON_DPAD_UP, B_UP); btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN, B_DOWN);
        btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT, B_LEFT); btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, B_RIGHT);
        int l = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT), r = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        if (l > 0) lt = (uint8_t)std::min(255, l / 128);
        if (r > 0) rt = (uint8_t)std::min(255, r / 128);
        ax = 0x80 + SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTX) / 256;
        ay = 0x80 + SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTY) / 256;
    }
    // scripted input for automated tests: VS2_PRESS="frame:button,..."
    static std::vector<std::pair<uint64_t, int>> script; static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* s = getenv("VS2_PRESS"))
            for (const char* q = s; *q;) { char* e; uint64_t f = strtoull(q, &e, 10); if (*e != ':') break; int b = (int)strtol(e + 1, &e, 10); script.push_back({f, b}); q = *e ? e + 1 : e; }
    }
    for (auto& [f, b] : script) if (g_frames >= f && g_frames < f + 6) pressed |= 1u << b;
    pressed |= card_autopilot_buttons();
    // automated exploration (testing): deterministic pseudo-random button presses
    static const long rseed = getenv("VS2_RANDOM_INPUT") ? atol(getenv("VS2_RANDOM_INPUT")) : 0;
    if (rseed && g_frames > 1500) {
        static uint32_t st = (uint32_t)rseed * 2654435761u, cur = 0; static uint64_t until = 0;
        if (g_frames >= until) {
            st = st * 1664525u + 1013904223u;
            // VS2_RANDOM_POOL="7+1,7,2,..." overrides the choices (bit numbers, '+' combines)
            static std::vector<uint32_t> pool = [] {
                std::vector<uint32_t> v;
                if (const char* p = getenv("VS2_RANDOM_POOL")) {
                    uint32_t m = 0;
                    for (const char* q = p;; ++q) {
                        if (*q >= '0' && *q <= '9') { m |= 1u << strtoul(q, (char**)&q, 10); --q; }
                        else if (*q == ',' || !*q) { if (m) v.push_back(m); m = 0; if (!*q) break; }
                    }
                }
                if (v.empty()) for (int b : {2, 2, 2, 3, 1, 4, 5, 6, 7, 4, 5, 9, 10, 2}) v.push_back(1u << b);
                return v;
            }();
            cur = pool[(st >> 16) % pool.size()];
            until = g_frames + 8 + ((st >> 8) % 24);
        }
        if (g_frames + 4 < until) pressed |= cur;
    }
    g_padButtons = ~pressed & 0xFFFF;
    g_padTrig[0] = rt; g_padTrig[1] = lt;
    g_padAxis[0] = (uint8_t)std::clamp(ax, 0, 255); g_padAxis[1] = (uint8_t)std::clamp(ay, 0, 255);
}

void frontend_shutdown() {
    ::prof_dump();
    vmu_flush();
    aica_shutdown();
    if (g_logLevel >= 1) print_unhandled();
    SDL_Quit();
}
void rc_run(uint32_t entry);

void frontend_vblank() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) g_quit = true;
        else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
            if (ev.key.keysym.sym == SDLK_ESCAPE) g_quit = true;
            if (ev.key.keysym.sym == SDLK_TAB && ev.type == SDL_KEYDOWN) g_unthrottled = !g_unthrottled;
            if (ev.key.keysym.sym == SDLK_F11 && ev.type == SDL_KEYDOWN)
                SDL_SetWindowFullscreen(g_win, (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            int b = key_bit(ev.key.keysym.sym);
            if (b >= 0) { if (ev.type == SDL_KEYDOWN) g_keyButtons |= 1u << b; else g_keyButtons &= ~(1u << b); }
        } else if (ev.type == SDL_CONTROLLERDEVICEADDED && !g_pad) g_pad = SDL_GameControllerOpen(ev.cdevice.which);
    }
    update_pad();
    // Boot: the memory-card screens are answered by the card autopilot
    // (src/hw/holly.cpp). Run that phase unthrottled and keep the window black, so
    // the first thing on screen is the SEGA logo. The game sees exactly the
    // same frames and inputs; only the presentation is skipped.
    extern bool g_cardFinished;
    const bool bootHidden = !g_cardFinished && g_frames < 3000;
    static bool wasHidden = true;
    if (!bootHidden && wasHidden) {
        wasHidden = false;
        audio_flush();                                           // drop sound queued while hidden
        LOGI("boot: memory-card phase done at frame %llu", (unsigned long long)g_frames);
        g_lastPresent = std::chrono::steady_clock::now();
    }
    int ww, wh; SDL_GL_GetDrawableSize(g_win, &ww, &wh);
    int dw = ww, dh = (int)((int64_t)ww * g_renderH / g_renderW);
    if (dh > wh) { dh = wh; dw = (int)((int64_t)wh * g_renderW / g_renderH); }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, renderer_fbo());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glViewport(0, 0, ww, wh);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    if (!bootHidden)
        glBlitFramebuffer(0, 0, g_renderW, g_renderH, (ww - dw) / 2, (wh - dh) / 2, (ww - dw) / 2 + dw, (wh - dh) / 2 + dh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    const auto swapStart = std::chrono::steady_clock::now();   // VS2_FRAMETIMES: work = previous present -> here
    static bool shownBlack = false;
    if (!bootHidden || !shownBlack) { SDL_GL_SwapWindow(g_win); shownBlack = true; }
    if (g_shotFrames.count(g_frames)) {
        std::vector<uint8_t> px; int w, h; renderer_read_pixels(px, w, h);
        char name[512]; std::snprintf(name, sizeof name, "%s/frame_%06llu.png", g_shotDir.c_str(), (unsigned long long)g_frames);
        write_png(name, px, w, h);
        std::fprintf(stderr, "[shot] %s (renders=%llu tris=%u)\n", name, (unsigned long long)g_renderedFrames, g_lastDrawnTris);
    }
    if (const char* b = getenv("VS2_BENCH")) {        // "from:to,..." - CPU and wall ms per frame per window
        struct Win { uint64_t from, to; timespec c0, t0; std::chrono::steady_clock::time_point w0; };
        static std::vector<Win> wins = [b] {
            std::vector<Win> v;
            for (const char* q = b; *q;) {
                char* e; Win w{}; w.from = strtoull(q, &e, 10);
                if (*e != ':') break;
                w.to = strtoull(e + 1, &e, 10); v.push_back(w);
                q = *e ? e + 1 : e;
            }
            return v;
        }();
        for (Win& w : wins) {
            if (g_frames == w.from) { clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &w.c0); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &w.t0); w.w0 = std::chrono::steady_clock::now(); }
            if (g_frames == w.to && w.to > w.from) {
                timespec c1, t1; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1);
                const double cpu = (c1.tv_sec - w.c0.tv_sec) * 1e3 + (c1.tv_nsec - w.c0.tv_nsec) / 1e6;
                const double main = (t1.tv_sec - w.t0.tv_sec) * 1e3 + (t1.tv_nsec - w.t0.tv_nsec) / 1e6;
                const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w.w0).count();
                std::fprintf(stderr, "[bench] frames %llu-%llu: main thread %.3f ms/frame, process cpu %.3f, wall %.3f\n",
                             (unsigned long long)w.from, (unsigned long long)w.to, main / (w.to - w.from), cpu / (w.to - w.from),
                             wall / (w.to - w.from));
            }
        }
    }
    if (g_quitAtFrame && g_frames >= g_quitAtFrame) g_quit = true;
    if (!g_unthrottled && !bootHidden) {
        // The display is the clock. With vsync on a ~60 Hz screen the swap
        // above already waited for the next refresh: one game frame per
        // refresh, evenly spaced. Otherwise (other refresh rates, vsync off or
        // not honoured, e.g. a hidden window) pace with a precise timer at the
        // game's 60 Hz. Audio follows via dynamic rate control (src/hw/aica.cpp).
        using clk = std::chrono::steady_clock;
        constexpr auto kFrame = std::chrono::nanoseconds(16666667);
        const auto now = clk::now();
        if (!(g_vsyncPacing && now - g_lastPresent > std::chrono::milliseconds(12))) {
            auto target = g_lastPresent + kFrame;
            if (now - target > std::chrono::milliseconds(100)) target = now;   // fell far behind: resync
            if (target - now > std::chrono::microseconds(1500)) std::this_thread::sleep_until(target - std::chrono::microseconds(1000));
            while (clk::now() < target) {}                                      // last ~1 ms: spin for precision
            g_lastPresent = target;
        } else {
            g_lastPresent = now;
        }
    }
    if (const char* pl = getenv("VS2_FRAMETIMES")) {   // present-to-present intervals, one per line (us)
        static FILE* ft = fopen(pl, "w"); static auto tp = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        extern uint64_t g_texUploads; static uint64_t lastUp = 0;
        extern uint64_t g_bench_gdReads; static uint64_t lastGd = 0;
        extern uint64_t g_renderUs; static uint64_t lastR = 0;
        if (ft) fprintf(ft, "%lld %lld %llu %llu %llu\n", (long long)std::chrono::duration_cast<std::chrono::microseconds>(now - tp).count(),
                        (long long)std::chrono::duration_cast<std::chrono::microseconds>(swapStart - tp).count(),
                        (unsigned long long)(g_texUploads - lastUp), (unsigned long long)(g_bench_gdReads - lastGd),
                        (unsigned long long)(g_renderUs - lastR));
        lastUp = g_texUploads; lastGd = g_bench_gdReads; lastR = g_renderUs;
        tp = now;
    }
    if ((g_frames % 300) == 0)
        LOGI("[frame %llu] renders=%llu tris=%u", (unsigned long long)g_frames, (unsigned long long)g_renderedFrames, g_lastDrawnTris);
}
}  // namespace vs2

using namespace vs2;

// --- sampling profiler (VS2_PROFILE=file): host PCs sampled every 1 ms of CPU time
static uintptr_t g_profBuf[1 << 20];
static volatile size_t g_profN = 0;
static void prof_sig(int, siginfo_t*, void* uc) {
    if (g_profN < (1 << 20)) g_profBuf[g_profN++] = (uintptr_t)((ucontext_t*)uc)->uc_mcontext.gregs[REG_RIP];
}
static void prof_start() {
    struct sigaction sa{}; sa.sa_sigaction = prof_sig; sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    itimerval tv{{0, 1000}, {0, 1000}}; setitimer(ITIMER_PROF, &tv, nullptr);
}
void prof_dump() {
    const char* p = getenv("VS2_PROFILE"); if (!p) return;
    itimerval tv{}; setitimer(ITIMER_PROF, &tv, nullptr);
    FILE* f = fopen(p, "w"); if (!f) return;
    // record the load bias so samples can be matched against `nm` output
    fprintf(f, "base %lx\n", (unsigned long)(uintptr_t)&prof_start);
    for (size_t i = 0; i < g_profN; ++i) fprintf(f, "%lx\n", (unsigned long)g_profBuf[i]);
    fclose(f);
}

static void usage(const char* a0) {
    std::fprintf(stderr,
        "usage: %s [options] <your Virtua Striker 2 disc image (.cdi)>\n"
        "  --scale N         internal render resolution = 640x480 * N (default 2)\n"
        "  --fullscreen      start fullscreen (F11 toggles)\n"
        "  --no-vsync        don't sync to the display (timer-paced 60 Hz instead)\n"
        "  --widescreen      16:9 with a wider horizontal field of view (2D screens stay 4:3)\n"
        "  --msaa N          anti-aliasing samples (default 4, 1 = off)\n"
        "  --no-aniso        disable mipmaps/anisotropic texture filtering\n"
        "  --original        render like the Dreamcast (640x480, no AA, no aniso)\n"
        "  --dump-textures   write every texture to <data>/textures/dump/<hash>.png\n"
        "  --card-ui         show the original memory-card screens\n"
        "                    (default: stop, record it, and ask for a rebuild)\n"
        "  --lang N          0 Japanese, 1 English (default), 2 German, 3 French, 4 Spanish, 5 Italian\n"
        "Saves, seeds and texture packs live in ~/.local/share/vs2-native/\n", a0);
}

int main(int argc, char** argv) {
    int scale = 2; bool fullscreen = false, dumpTex = false, widescreen = false, noVsync = false;
    const char* disc = nullptr;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--scale" && i + 1 < argc) scale = std::clamp(atoi(argv[++i]), 1, 8);
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--no-vsync") noVsync = true;
        else if (a == "--widescreen") widescreen = true;
        else if (a == "--msaa" && i + 1 < argc) g_msaa = atoi(argv[++i]);
        else if (a == "--no-aniso") g_aniso = false;
        else if (a == "--original") { g_msaa = 1; g_aniso = false; scale = 1; }
        else if (a == "--dump-textures") dumpTex = true;
        else if (a == "--card-ui") setenv("VS2_CARD_UI", "1", 1);
        else if (a == "--lang" && i + 1 < argc) setenv("VS2_LANG", argv[++i], 1);
        else if (a == "-h" || a == "--help") { usage(argv[0]); return 0; }
        else disc = argv[i];
    }
    if (!disc) { usage(argv[0]); return 1; }
    g_renderW = 640 * scale; g_renderH = 480 * scale;
    if (widescreen) {
        g_renderW = (g_renderH * 16 / 9 + 1) & ~1;
        g_widescreen = true;
        g_wideVisW = 480.0f * 16.0f / 9.0f;
    }
    if (const char* s = getenv("VS2_SHOTS"))
        for (const char* q = s; *q;) { char* e; g_shotFrames.insert(strtoull(q, &e, 10)); q = *e ? e + 1 : e; }
    if (const char* d = getenv("VS2_SHOTDIR")) g_shotDir = d;
    if (const char* qf = getenv("VS2_QUIT_FRAME")) g_quitAtFrame = strtoull(qf, nullptr, 10);
    if (getenv("VS2_FAST")) g_unthrottled = true;
    if (const char* l = getenv("VS2_LOG")) g_logLevel = atoi(l);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) { std::fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    int winW = 1280, winH = 960;
    if (const char* ws = getenv("VS2_WINSIZE")) std::sscanf(ws, "%dx%d", &winW, &winH);
    g_win = SDL_CreateWindow("Virtua Striker 2", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH,
                             SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (!g_win) { std::fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    SDL_GLContext ctx = SDL_GL_CreateContext(g_win);
    if (!ctx) { std::fprintf(stderr, "GL context: %s\n", SDL_GetError()); return 1; }
    // Vsync when the screen refreshes at ~60 Hz (the game's rate); otherwise
    // free-running swaps paced by the timer in frontend_vblank.
    {
        SDL_DisplayMode dm{};
        const int hz = SDL_GetWindowDisplayMode(g_win, &dm) == 0 ? dm.refresh_rate : 0;
        const bool want = !getenv("VS2_FAST") && !noVsync && hz >= 59 && hz <= 61;
        g_vsyncPacing = want && SDL_GL_SetSwapInterval(1) == 0;
        if (!g_vsyncPacing) SDL_GL_SetSwapInterval(0);
        LOGI("display %d Hz: %s", hz, g_vsyncPacing ? "vsync, one frame per refresh" : "timer-paced 60 Hz");
    }
    if (!vs2gl::load(SDL_GL_GetProcAddress)) return 1;
    renderer_init();
    // The emulated frame must finish within one display refresh; ask the
    // desktop for a higher scheduling priority (rtkit on Linux, no root
    // needed) so other processes don't push a frame past the vsync.
    if (!getenv("VS2_FAST")) {
        const int pr = SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
        LOGI("main thread priority: %s", pr == 0 ? "high" : SDL_GetError());
    }
    {
        SDL_AudioSpec want{}, have{};
        want.freq = 44100; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 512;
        want.callback = [](void*, Uint8* stream, int len) { audio_pull((int16_t*)stream, len / 4); };
        if (SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0)) { SDL_PauseAudioDevice(dev, 0); g_audioOpen = !getenv("VS2_FAST"); }
        else std::fprintf(stderr, "audio: %s (continuing without sound)\n", SDL_GetError());
    }
    {
        std::string dir = getenv("XDG_DATA_HOME") ? std::string(getenv("XDG_DATA_HOME")) : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share";
        dir += "/vs2-native";
        std::string cmd = "mkdir -p '" + dir + "/textures'"; if (std::system(cmd.c_str()) != 0) {}
        g_vmuPath = getenv("VS2_VMU") ? getenv("VS2_VMU") : dir + "/vmu_a1.bin";
        texture_pack_init(dir + "/textures", dumpTex);
        if (const char* l = getenv("VS2_LANG")) g_language = atoi(l);
    }
    uint32_t entry;
    if (!boot_from_disc(disc, &entry)) return 1;
    if (getenv("VS2_PROFILE")) prof_start();
#ifdef VS2_RECOMP
    rc_run(entry);              // the whole game runs as native code
#else
    while (!g_quit) interp_run(50000000);
#endif
    frontend_shutdown();
    return 0;
}
