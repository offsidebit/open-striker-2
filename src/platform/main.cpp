// SDL2 + OpenGL frontend: options, the window, the frame loop (presentation,
// screenshots, pacing). Input, diagnostics and PNG output live in their own
// files (frontend.h).
#include "bindings.h"
#include "cheats.h"
#include <ctime>
#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "dc.h"
#include "frontend.h"
#include "quality.h"
#include "texture_upscale.h"
#include "gpu_models.h"
#include "renderer.h"
#include "host.h"

namespace vs2gl {
#define VS2_DEF(T, N) T N = nullptr;
VS2_GL_FUNCS(VS2_DEF)
VS2_GL_OPTIONAL(VS2_DEF)
#undef VS2_DEF
bool load(void* (*getProc)(const char*)) {
    bool ok = true;
#define VS2_LOAD(T, N)                                \
    N = (T)getProc(#N);                               \
    if (!N) {                                         \
        std::fprintf(stderr, "GL: missing %s\n", #N); \
        ok = false;                                   \
    }
    VS2_GL_FUNCS(VS2_LOAD)
#undef VS2_LOAD
#define VS2_LOAD(T, N) N = (T)getProc(#N);
    VS2_GL_OPTIONAL(VS2_LOAD)
#undef VS2_LOAD
    return ok;
}
}  // namespace vs2gl
using namespace vs2gl;

namespace vs2 {

static bool g_nativeRes = false;   // --native-res: render at the window's resolution
bool boot_from_disc(const std::string& discPath, uint32_t* entry);
extern std::string g_vmuPath;
extern int g_language;
void vmu_flush();
void texture_pack_init(const std::string& pack, bool dump);
void audio_pull(int16_t* out, int frames);
void audio_flush();
uint64_t audio_stalls();
int audio_reserve_ms();
static bool g_audioOpen = false;
void aica_shutdown();

static SDL_Window* g_win = nullptr;
static std::set<uint64_t> g_shotFrames;
static std::string g_shotDir = ".";
static bool g_unthrottled = false;
static uint64_t g_quitAtFrame = 0;
static auto g_lastPresent = std::chrono::steady_clock::now();

// VS2_RAM_DUMP=<frame>:<file>[,<frame>:<file>...]: writes the 16 MB of main RAM after that frame (a development aid:
// two runs that should be equivalent, e.g. with and without VS2_DISABLE_REWRITES, are compared byte for byte).
static void dump_ram_if_asked() {
    static const char* spec = getenv("VS2_RAM_DUMP");
    if (!spec) return;
    for (const char* p = spec; *p;) {
        char* end = nullptr;
        const uint64_t frame = strtoull(p, &end, 10);
        if (*end != ':') return;
        const char* path = end + 1;
        const char* stop = strchr(path, ',');
        const std::string file(path, stop ? stop : path + strlen(path));
        if (frame == g_frames) {
            if (FILE* f = fopen(file.c_str(), "wb")) {
                fwrite(g_ram, 1, kRamSize, f);
                fclose(f);
                fprintf(stderr, "[ramdump] frame %llu -> %s\n", (unsigned long long)frame, file.c_str());
            }
        }
        if (!stop) return;
        p = stop + 1;
    }
}
static bool g_vsyncPacing = false;   // swap waits for a ~60 Hz refresh

// How evenly a played session ran, kept in <data>/session_last.txt: the sound card and the display of the player's
// computer are what the scripted runs do not have.
static struct {
    uint64_t frames = 0, late = 0;   // shown; more than 25 ms after the one before
    double longestMs = 0;
    std::chrono::steady_clock::time_point last{};
} g_pacing;
static void pacing_frame() {
    const auto now = std::chrono::steady_clock::now();
    if (g_pacing.frames++) {
        const double ms = std::chrono::duration<double, std::milli>(now - g_pacing.last).count();
        g_pacing.late += ms > 25.0;
        g_pacing.longestMs = std::max(g_pacing.longestMs, ms);
    }
    g_pacing.last = now;
}
static void pacing_write() {
    if (!g_pacing.frames || getenv("VS2_FAST")) return;
    if (FILE* f = std::fopen((bindings::data_dir() + "/session_last.txt").c_str(), "w")) {
        const char* driver = SDL_GetCurrentAudioDriver();
        std::fprintf(f, "frames %llu, late %llu, longest %.1f ms, %s\nsound ran dry %llu times, %d ms kept queued, %s\n",
                     (unsigned long long)g_pacing.frames, (unsigned long long)g_pacing.late, g_pacing.longestMs,
                     g_vsyncPacing ? "paced by the display" : "paced by the timer",
                     (unsigned long long)audio_stalls(), audio_reserve_ms(), driver ? driver : "no sound");
        std::fclose(f);
    }
}

void frontend_shutdown() {
    profiler_dump();
    pacing_write();
    vmu_flush();
    aica_shutdown();
    if (g_logLevel >= 1) print_unhandled();
    SDL_Quit();
}
void rc_run(uint32_t entry);

void frontend_vblank() {
    // Development speed (VS2_DRAW_ONLY_SHOTS): rasterise only the frames we are
    // going to look at. The game's own work - and the frame hashes - are
    // unchanged, so a scripted run still verifies; it just does not spend the
    // time in the software rasteriser on frames nobody sees.
    static const bool drawOnlyShots = getenv("VS2_DRAW_ONLY_SHOTS") != nullptr;
    // frontend_vblank runs after the frame's vblank interrupt has counted it, so the
    // frame about to be produced is g_frames + 1.
    render::g_drawEnabled = !drawOnlyShots || g_shotFrames.count(g_frames + 1) != 0;
    // Fullscreen on a large display used to render at the small game resolution
    // and stretch it over the screen; match the window instead so every pixel is
    // a rendered pixel (the projection keeps its aspect, so the view is the same).
    if (g_nativeRes || (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN_DESKTOP)) {
        int ww, wh;
        SDL_GL_GetDrawableSize(g_win, &ww, &wh);
        const float aspect = g_widescreen ? 16.0f / 9.0f : 4.0f / 3.0f;
        const int h = std::min(wh, 4096);
        const int w = std::min((int)(h * aspect + 0.5f), 4096);
        render::render_resize(w, h);
    }
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT)
            g_quit = true;
        else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
            if (ev.key.keysym.sym == SDLK_ESCAPE) g_quit = true;
            if (ev.key.keysym.sym == SDLK_TAB && ev.type == SDL_KEYDOWN) g_unthrottled = !g_unthrottled;
            if (ev.key.keysym.sym == SDLK_F9 && ev.type == SDL_KEYDOWN && !ev.key.repeat)
                vs2::game::g_cheatGoalsPending += 4;   // cheat: four goals for the player (applied during the match)
            if (ev.key.keysym.sym == SDLK_F10 && ev.type == SDL_KEYDOWN && !ev.key.repeat)
                vs2::game::g_cheatClockPending += 600;   // cheat: ten seconds off the match clock
            if (ev.key.keysym.sym == SDLK_F11 && ev.type == SDL_KEYDOWN)
                SDL_SetWindowFullscreen(g_win, (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN_DESKTOP)
                                                   ? 0
                                                   : SDL_WINDOW_FULLSCREEN_DESKTOP);
        }
        input_handle_event(ev);
    }
    input_update();
    // Boot: the memory-card screens are answered by the card autopilot
    // (src/hw/holly.cpp). Run that phase unthrottled and keep the window black, so
    // the first thing on screen is the SEGA logo. The game sees exactly the
    // same frames and inputs; only the presentation is skipped.
    const bool bootHidden = !g_cardFinished && g_frames < 3000;
    static bool wasHidden = true;
    if (!bootHidden && wasHidden) {
        wasHidden = false;
        audio_flush();                                           // drop sound queued while hidden
        LOGI("boot: memory-card phase done at frame %llu", (unsigned long long)g_frames);
        g_lastPresent = std::chrono::steady_clock::now();
    }
    int ww, wh;
    SDL_GL_GetDrawableSize(g_win, &ww, &wh);
    int dw = ww, dh = (int)((int64_t)ww * g_renderH / g_renderW);
    if (dh > wh) {
        dh = wh;
        dw = (int)((int64_t)wh * g_renderW / g_renderH);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, render::framebuffer());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glViewport(0, 0, ww, wh);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!bootHidden)
        glBlitFramebuffer(0, 0, g_renderW, g_renderH, (ww - dw) / 2, (wh - dh) / 2, (ww - dw) / 2 + dw,
                          (wh - dh) / 2 + dh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    const auto swapStart = std::chrono::steady_clock::now();   // VS2_FRAMETIMES: work = previous present -> here
    static bool shownBlack = false;
    if (!bootHidden || !shownBlack) {
        SDL_GL_SwapWindow(g_win);
        shownBlack = true;
    }
    if (g_shotFrames.count(g_frames)) {
        std::vector<uint8_t> px;
        int w, h;
        render::read_pixels(px, w, h);
        char name[512];
        std::snprintf(name, sizeof name, "%s/frame_%06llu.png", g_shotDir.c_str(), (unsigned long long)g_frames);
        write_png(name, px, w, h);
        std::fprintf(stderr, "[shot] %s (renders=%llu tris=%u)\n", name, (unsigned long long)render::g_drawnFrames,
                     render::g_lastTriangles);
    }
    bench_frame();
    dump_ram_if_asked();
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
            if (target - now > std::chrono::microseconds(1500))
                std::this_thread::sleep_until(target - std::chrono::microseconds(1000));
            while (clk::now() < target) {}                                      // last ~1 ms: spin for precision
            g_lastPresent = target;
        } else {
            g_lastPresent = now;
        }
    }
    frametimes_frame(swapStart);
    if (!g_unthrottled && !bootHidden) pacing_frame();
    if ((g_frames % 300) == 0)
        LOGI("[frame %llu] renders=%llu tris=%u", (unsigned long long)g_frames, (unsigned long long)render::g_drawnFrames,
             render::g_lastTriangles);
}
}  // namespace vs2

using namespace vs2;

static void usage(const char* a0) {
    std::fprintf(stderr,
                 "usage: %s [options] <your Virtua Striker 2 disc image (.cdi)>\n"
                 "  --scale N         internal render resolution = 640x480 * N (default 2)\n"
                 "  --fullscreen      start fullscreen (F11 toggles)\n"
                 "  --no-vsync        don't sync to the display (timer-paced 60 Hz instead)\n"
                 "  --widescreen      16:9 with a wider horizontal field of view (2D screens stay 4:3)\n"
                 "  --hud-edges       with --widescreen: the match HUD's side panels move to the screen edges\n"
                 "  --msaa N          anti-aliasing samples (default 4, 1 = off)\n"
                 "  --no-aniso        disable mipmaps/anisotropic texture filtering\n"
                 "  --ssaa N          supersampling: draw at N x N the render size and filter down (default 1)\n"
                 "  --alpha-coverage  anti-aliased edges on cut-out textures (crowd, nets; needs --msaa)\n"
                 "  --alpha-mips      mipmaps that keep the colour of cut-out and translucent textures\n"
                 "  --gpu-transform   (experimental) transform and light model meshes on the GPU\n"
                 "  --tex-upscale N   upscale every texture N times (2..4) once when it is loaded\n"
                 "  --quality high    --msaa 4 --alpha-coverage --alpha-mips --tex-upscale 2 (+ anisotropic filtering)\n"

                 "  --native-res      always render at the window's resolution (sharper)\n"
                 "  --original        render like the Dreamcast (640x480, no AA, no aniso)\n"
                 "  --dump-textures   write every texture to <data>/textures/dump/<hash>.png\n"
                 "  --card-ui         show the original memory-card screens\n"
                 "                    (default: stop, record it, and ask for a rebuild)\n"
                 "  --lang N          0 Japanese, 1 English (default), 2 German, 3 French, 4 Spanish, 5 Italian\n"
                 "Saves, seeds and texture packs live in %s\n",
                 a0, host::data_dir().c_str());
}

int main(int argc, char** argv) {
    if (const char* g = getenv("VS2_CHEAT_GOALS")) vs2::game::g_cheatGoalsPending += atoi(g);   // test aid for the F9 cheat
    if (const char* g = getenv("VS2_CHEAT_CLOCK")) vs2::game::g_cheatClockPending += atoi(g);   // and F10
    int scale = 2;
    bool fullscreen = false, dumpTex = false, widescreen = false, noVsync = false;
    const char* disc = nullptr;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--scale" && i + 1 < argc)
            scale = std::clamp(atoi(argv[++i]), 1, 8);
        else if (a == "--fullscreen")
            fullscreen = true;
        else if (a == "--no-vsync")
            noVsync = true;
        else if (a == "--widescreen")
            widescreen = true;
        else if (a == "--msaa" && i + 1 < argc)
            g_msaa = atoi(argv[++i]);
        else if (a == "--no-aniso")
            g_aniso = false;
        else if (a == "--ssaa" && i + 1 < argc)
            g_ssaa = std::clamp(atoi(argv[++i]), 1, 4);
        else if (a == "--alpha-coverage")
            g_alphaToCoverage = true;
        else if (a == "--alpha-mips")
            g_alphaMips = true;
        else if (a == "--hud-edges")
            g_hudEdges = true;
        else if (a == "--gpu-transform")
            g_gpuTransform = true;
        else if (a == "--tex-upscale" && i + 1 < argc)
            g_texUpscale = std::clamp(atoi(argv[++i]), 1, 4);
        else if (a == "--quality" && i + 1 < argc) {
            const std::string level = argv[++i];
            if (level == "high") {   // supersampling is left out: about 4x the GPU time (--ssaa 2 adds it)
                g_msaa = 4;
                g_aniso = true;
                g_alphaToCoverage = true;
                g_alphaMips = true;
                g_texUpscale = 2;
            } else if (level != "default") {
                std::fprintf(stderr, "--quality: 'high' or 'default'\n");
                return 1;
            }
        }
        else if (a == "--native-res")
            g_nativeRes = true;
        else if (a == "--original") {
            g_msaa = 1;
            g_aniso = false;
            scale = 1;
        } else if (a == "--dump-textures")
            dumpTex = true;
        else if (a == "--card-ui")
            host::set_environment("VS2_CARD_UI", "1");
        else if (a == "--lang" && i + 1 < argc)
            host::set_environment("VS2_LANG", argv[++i]);
        else if (a == "-h" || a == "--help") {
            usage(argv[0]);
            return 0;
        } else
            disc = argv[i];
    }
    if (!disc) {
        usage(argv[0]);
        return 1;
    }
    g_renderW = 640 * scale;
    g_renderH = 480 * scale;
    if (widescreen) {
        g_renderW = (g_renderH * 16 / 9 + 1) & ~1;
        g_widescreen = true;
        g_wideVisW = 480.0f * 16.0f / 9.0f;
    }
    if (const char* s = getenv("VS2_SHOTS"))
        for (const char* q = s; *q;) {
            char* e;
            g_shotFrames.insert(strtoull(q, &e, 10));
            q = *e ? e + 1 : e;
        }
    if (const char* d = getenv("VS2_SHOTDIR")) g_shotDir = d;
    if (const char* qf = getenv("VS2_QUIT_FRAME")) g_quitAtFrame = strtoull(qf, nullptr, 10);
    if (getenv("VS2_FAST")) g_unthrottled = true;
    input_replay_setup();
    if (const char* l = getenv("VS2_LOG")) g_logLevel = atoi(l);
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");   // every pixel of a scaled desktop
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);   // macOS has no other core profile
#endif
    int winW = 1280, winH = 960;
    if (const char* ws = getenv("VS2_WINSIZE")) std::sscanf(ws, "%dx%d", &winW, &winH);
    g_win = SDL_CreateWindow("Virtua Striker 2", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH,
                             SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
                                 (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (!g_win) {
        std::fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GLContext ctx = SDL_GL_CreateContext(g_win);
    if (!ctx) {
        std::fprintf(stderr, "GL context: %s\n", SDL_GetError());
        return 1;
    }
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
    render::init();
    // The emulated frame must finish within one display refresh; ask the
    // desktop for a higher scheduling priority (rtkit on Linux, no root
    // needed) so other processes don't push a frame past the vsync.
    if (!getenv("VS2_FAST")) {
        const int pr = SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
        LOGI("main thread priority: %s", pr == 0 ? "high" : SDL_GetError());
    }
    {
        SDL_AudioSpec want{}, have{};
        want.freq = 44100;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 512;
        want.callback = [](void*, Uint8* stream, int len) { audio_pull((int16_t*)stream, len / 4); };
        if (SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0)) {
            SDL_PauseAudioDevice(dev, 0);
            g_audioOpen = !getenv("VS2_FAST");
        } else
            std::fprintf(stderr, "audio: %s (continuing without sound)\n", SDL_GetError());
    }
    {
        const std::string dir = host::data_dir();
        std::error_code failed;   // without the folder nothing can be saved, but the game runs
        std::filesystem::create_directories(dir + "/textures", failed);
        g_vmuPath = getenv("VS2_VMU") ? getenv("VS2_VMU") : dir + "/vmu_a1.bin";
        texture_pack_init(dir + "/textures", dumpTex);
        if (const char* l = getenv("VS2_LANG")) g_language = atoi(l);
    }
    uint32_t entry;
    if (!boot_from_disc(disc, &entry)) return 3;   // the launcher explains this status
    if (getenv("VS2_PROFILE") && !getenv("VS2_PROFILE_FROM")) profiler_start();
    rc_run(entry);
    frontend_shutdown();
    return 0;
}
