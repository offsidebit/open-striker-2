// Input: the host keyboard and game controllers mapped onto the Dreamcast pad,
// plus the scripted input of automated runs (VS2_PRESS, VS2_RANDOM_INPUT).
#include <SDL2/SDL.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "bindings.h"
#include "dc.h"
#include "frontend.h"

namespace vs2 {
extern std::string g_vmuPath;
namespace {
// Input journal (always on, tiny): every change of the pad state is appended to
// <data>/input_last.jnl as "frame buttons rt lt ax ay" (hex), after a first line "rtc <unix seconds>" with the
// RTC's base (the game reads the clock), and the VMU as it was at the start is kept as input_last.vmu. A rare
// event (the ball teleport) can then be replayed from boot with VS2_REPLAY_INPUT=<file> VS2_VMU=<vmu copy> and
// --widescreen when the session was played so. input_journal_keep(tag) copies both under another name.
std::string journal_dir() {
    const char* x = getenv("XDG_DATA_HOME");
    return (x ? std::string(x) : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share") + "/vs2-native";
}
FILE* g_journal = nullptr;
uint32_t g_jState[5] = {~0u, 0, 0, 0, 0};
}  // namespace

void input_replay_setup() {
    const char* path = getenv("VS2_REPLAY_INPUT");
    if (!path || getenv("VS2_RTC_BASE")) return;
    if (FILE* f = std::fopen(path, "r")) {
        char base[64];
        if (std::fscanf(f, "rtc %63s", base) == 1) setenv("VS2_RTC_BASE", base, 1);
        std::fclose(f);
    }
}

void input_journal_keep(const std::string& tag) {
    if (g_journal) std::fflush(g_journal);
    std::error_code ec;
    const std::string d = journal_dir();
    std::filesystem::copy_file(d + "/input_last.jnl", d + "/input_" + tag + ".jnl", std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::copy_file(d + "/input_last.vmu", d + "/input_" + tag + ".vmu", std::filesystem::copy_options::overwrite_existing, ec);
}

namespace {
SDL_GameController* g_pad = nullptr;
uint32_t g_heldKeys = 0, g_heldMouse = 0;   // one bit per bindings::Control

// The bindings of this session: the defaults, changed by what <data>/config.ini names (the launcher writes it).
const bindings::Map& binding_map() {
    static const bindings::Map map = bindings::from_settings(bindings::load_settings());
    return map;
}
}  // namespace

enum {
    B_C = 0,
    B_B = 1,
    B_A = 2,
    B_START = 3,
    B_UP = 4,
    B_DOWN = 5,
    B_LEFT = 6,
    B_RIGHT = 7,
    B_Z = 8,
    B_Y = 9,
    B_X = 10,
    B_D = 11
};
// The Dreamcast button bit of each bindings::Control (the two triggers are analogue, not bits).
static constexpr int kControlBit[bindings::kControlCount] = {B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X,
                                                             B_Y,  B_START, B_C,   B_Z,     -1,  -1};
void input_update() {
    // Deterministic runs (VS2_FAST: benchmarks, the oracle, the rewrite checker)
    // take only scripted input: a controller left connected to the machine must
    // not leak into them.
    static const bool hostInput = getenv("VS2_FAST") == nullptr;
    uint32_t held = hostInput ? (g_heldKeys | g_heldMouse) : 0;   // bindings::Control bits
    int analogue[2] = {0, 0};                                     // left and right trigger from a controller axis
    int ax = 0x80, ay = 0x80;
    if (g_pad && hostInput) {
        const bindings::Map& map = binding_map();
        for (int control = 0; control < bindings::kControlCount; ++control) {
            const bindings::Source& source = map.source[control][bindings::kPad];
            if (source.kind == bindings::Source::kPadButton) {
                if (SDL_GameControllerGetButton(g_pad, (SDL_GameControllerButton)source.code)) held |= 1u << control;
            } else if (source.kind == bindings::Source::kPadAxis) {
                const int value = SDL_GameControllerGetAxis(g_pad, (SDL_GameControllerAxis)source.code) * source.direction;
                if (control >= bindings::kLeftTrigger) {
                    if (value > 0) analogue[control - bindings::kLeftTrigger] = std::min(255, value / 128);
                } else if (value > 16000) {
                    held |= 1u << control;
                }
            }
        }
        ax = 0x80 + SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTX) / 256;
        ay = 0x80 + SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTY) / 256;
    }
    uint32_t pressed = 0;
    for (int control = 0; control < bindings::kLeftTrigger; ++control)
        if (held & (1u << control)) pressed |= 1u << kControlBit[control];
    const uint8_t lt = (held & (1u << bindings::kLeftTrigger)) ? 255 : (uint8_t)analogue[0];
    const uint8_t rt = (held & (1u << bindings::kRightTrigger)) ? 255 : (uint8_t)analogue[1];
    // scripted input for automated tests: VS2_PRESS="frame:button,..."
    static std::vector<std::pair<uint64_t, int>> script;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* s = getenv("VS2_PRESS"))
            for (const char* q = s; *q;) {
                char* e;
                uint64_t f = strtoull(q, &e, 10);
                if (*e != ':') break;
                int b = (int)strtol(e + 1, &e, 10);
                script.push_back({f, b});
                q = *e ? e + 1 : e;
            }
    }
    for (auto& [f, b] : script)
        if (g_frames >= f && g_frames < f + 6) pressed |= 1u << b;
    pressed |= card_autopilot_buttons();
    // automated exploration (testing): deterministic pseudo-random button presses
    static const long rseed = getenv("VS2_RANDOM_INPUT") ? atol(getenv("VS2_RANDOM_INPUT")) : 0;
    if (rseed && g_frames > 1500) {
        static uint32_t st = (uint32_t)rseed * 2654435761u, cur = 0;
        static uint64_t until = 0;
        if (g_frames >= until) {
            st = st * 1664525u + 1013904223u;
            // VS2_RANDOM_POOL="7+1,7,2,..." overrides the choices (bit numbers, '+' combines)
            static std::vector<uint32_t> pool = [] {
                std::vector<uint32_t> v;
                if (const char* p = getenv("VS2_RANDOM_POOL")) {
                    uint32_t m = 0;
                    for (const char* q = p;; ++q) {
                        if (*q >= '0' && *q <= '9') {
                            m |= 1u << strtoul(q, (char**)&q, 10);
                            --q;
                        } else if (*q == ',' || !*q) {
                            if (m) v.push_back(m);
                            m = 0;
                            if (!*q) break;
                        }
                    }
                }
                if (v.empty())
                    for (int b : {2, 2, 2, 3, 1, 4, 5, 6, 7, 4, 5, 9, 10, 2}) v.push_back(1u << b);
                return v;
            }();
            cur = pool[(st >> 16) % pool.size()];
            until = g_frames + 8 + ((st >> 8) % 24);
        }
        if (g_frames + 4 < until) pressed |= cur;
    }
    // Replay of a journal (VS2_REPLAY_INPUT) replaces every other source.
    static const char* replayPath = getenv("VS2_REPLAY_INPUT");
    if (replayPath) {
        static std::vector<std::array<uint64_t, 6>> rec;
        static size_t pos = 0;
        static bool loaded = false;
        if (!loaded) {
            loaded = true;
            if (FILE* f = std::fopen(replayPath, "r")) {
                unsigned long long fr, b, r, l, x, y;
                char line[128];
                while (std::fgets(line, sizeof line, f))
                    if (std::sscanf(line, "%llx %llx %llx %llx %llx %llx", &fr, &b, &r, &l, &x, &y) == 6)
                        rec.push_back({fr, b, r, l, x, y});   // the "rtc" line is read by input_replay_setup
                std::fclose(f);
            }
        }
        static uint64_t cur[5] = {0xFFFF, 0, 0, 0x80, 0x80};
        while (pos < rec.size() && rec[pos][0] <= g_frames) {
            for (int i = 0; i < 5; ++i) cur[i] = rec[pos][i + 1];
            ++pos;
        }
        g_padButtons = (uint32_t)cur[0];
        g_padTrig[0] = (uint8_t)cur[1];
        g_padTrig[1] = (uint8_t)cur[2];
        g_padAxis[0] = (uint8_t)cur[3];
        g_padAxis[1] = (uint8_t)cur[4];
        return;
    }
    g_padButtons = ~pressed & 0xFFFF;
    g_padTrig[0] = rt;
    g_padTrig[1] = lt;
    g_padAxis[0] = (uint8_t)std::clamp(ax, 0, 255);
    g_padAxis[1] = (uint8_t)std::clamp(ay, 0, 255);
    if (hostInput) {   // deterministic (VS2_FAST) runs are scripted and need no journal
        if (!g_journal) {
            const std::string d = journal_dir();
            std::error_code ec;
            std::filesystem::copy_file(g_vmuPath.empty() ? d + "/vmu_a1.bin" : g_vmuPath, d + "/input_last.vmu",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            g_journal = std::fopen((d + "/input_last.jnl").c_str(), "w");
            if (g_journal) std::fprintf(g_journal, "rtc %.6f\n", aica_rtc_base());
        }
        const uint32_t now[5] = {g_padButtons, g_padTrig[0], g_padTrig[1], g_padAxis[0], g_padAxis[1]};
        if (g_journal && std::memcmp(now, g_jState, sizeof now) != 0) {
            std::memcpy(g_jState, now, sizeof now);
            std::fprintf(g_journal, "%llx %x %x %x %x %x\n", (unsigned long long)g_frames, now[0], now[1], now[2], now[3], now[4]);
            std::fflush(g_journal);
        }
    }
}

void input_handle_event(const SDL_Event& ev) {
    const bool key = ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP;
    const bool mouse = ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP;
    if (key || mouse) {
        const bindings::Map& map = binding_map();
        const int device = key ? bindings::kKeyboard : bindings::kMouse;
        const bindings::Source::Kind kind = key ? bindings::Source::kKey : bindings::Source::kMouseButton;
        const int code = key ? (int)ev.key.keysym.sym : (int)ev.button.button;
        const bool down = ev.type == SDL_KEYDOWN || ev.type == SDL_MOUSEBUTTONDOWN;
        uint32_t& held = key ? g_heldKeys : g_heldMouse;
        for (int control = 0; control < bindings::kControlCount; ++control) {
            const bindings::Source& source = map.source[control][device];
            if (source.kind != kind || source.code != code) continue;
            if (down)
                held |= 1u << control;
            else
                held &= ~(1u << control);
        }
    } else if (ev.type == SDL_CONTROLLERDEVICEADDED && !g_pad) {
        g_pad = SDL_GameControllerOpen(ev.cdevice.which);
    }
}

}  // namespace vs2
