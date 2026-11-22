// Input: the host keyboard and game controllers mapped onto the Dreamcast pad,
// plus the scripted input of automated runs (VS2_PRESS, VS2_RANDOM_INPUT).
#include <SDL2/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

#include "dc.h"
#include "frontend.h"

namespace vs2 {
namespace {
SDL_GameController* g_pad = nullptr;
uint32_t g_keyButtons = 0, g_padBtnBits = 0;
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
static int key_bit(SDL_Keycode k) {
    switch (k) {
        case SDLK_UP: return B_UP;
        case SDLK_DOWN: return B_DOWN;
        case SDLK_LEFT: return B_LEFT;
        case SDLK_RIGHT: return B_RIGHT;
        case SDLK_z: return B_A;
        case SDLK_x: return B_B;
        case SDLK_a: return B_X;
        case SDLK_s: return B_Y;
        case SDLK_RETURN: return B_START;
        case SDLK_c: return B_C;
        case SDLK_d: return B_Z;
    }
    return -1;
}
void input_update() {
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
        auto btn = [&](SDL_GameControllerButton b, int bit) {
            if (SDL_GameControllerGetButton(g_pad, b)) pressed |= 1u << bit;
        };
        btn(SDL_CONTROLLER_BUTTON_A, B_A);
        btn(SDL_CONTROLLER_BUTTON_B, B_B);
        btn(SDL_CONTROLLER_BUTTON_X, B_X);
        btn(SDL_CONTROLLER_BUTTON_Y, B_Y);
        btn(SDL_CONTROLLER_BUTTON_START, B_START);
        btn(SDL_CONTROLLER_BUTTON_DPAD_UP, B_UP);
        btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN, B_DOWN);
        btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT, B_LEFT);
        btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, B_RIGHT);
        int l = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT),
            r = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        if (l > 0) lt = (uint8_t)std::min(255, l / 128);
        if (r > 0) rt = (uint8_t)std::min(255, r / 128);
        ax = 0x80 + SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTX) / 256;
        ay = 0x80 + SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTY) / 256;
    }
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
    g_padButtons = ~pressed & 0xFFFF;
    g_padTrig[0] = rt;
    g_padTrig[1] = lt;
    g_padAxis[0] = (uint8_t)std::clamp(ax, 0, 255);
    g_padAxis[1] = (uint8_t)std::clamp(ay, 0, 255);
}

void input_handle_event(const SDL_Event& ev) {
    if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
        const int b = key_bit(ev.key.keysym.sym);
        if (b >= 0) {
            if (ev.type == SDL_KEYDOWN)
                g_keyButtons |= 1u << b;
            else
                g_keyButtons &= ~(1u << b);
        }
    } else if (ev.type == SDL_CONTROLLERDEVICEADDED && !g_pad) {
        g_pad = SDL_GameControllerOpen(ev.cdevice.which);
    }
}

}  // namespace vs2
