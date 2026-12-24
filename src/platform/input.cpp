// Input: the host keyboard, mouse and joysticks mapped onto the two Dreamcast pads, plus the scripted input of
// automated runs (VS2_PRESS, VS2_PRESS_P2, VS2_RANDOM_INPUT).
#include <SDL2/SDL.h>

#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bindings.h"
#include "dc.h"
#include "frontend.h"
#include "cheats.h"
#include "joysticks.h"

namespace vs2 {
extern std::string g_vmuPath;
namespace {
// Input journal (always on, tiny): every change of a pad's state is appended to
// <data>/input_last.jnl as "frame buttons rt lt ax ay" (hex; port B: "p2 frame connected buttons rt lt ax ay"), after a first line "rtc <unix seconds>" with the
// RTC's base (the game reads the clock), and the VMU as it was at the start is kept as input_last.vmu. A rare
// event (the ball teleport) can then be replayed from boot with VS2_REPLAY_INPUT=<file> VS2_VMU=<vmu copy> and
// --widescreen when the session was played so. input_journal_keep(tag) copies both under another name.
std::string journal_dir() {
    const char* x = getenv("XDG_DATA_HOME");
    return (x ? std::string(x) : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share") + "/vs2-native";
}
FILE* g_journal = nullptr;
PadState g_journalled[2] = {{false}, {false}};   // as last written; port A is always connected, so it is written at once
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
std::set<int> g_heldKeys, g_heldButtons;   // SDL_Keycode, mouse button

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
// The Dreamcast button bit of each digital bindings::Control (the triggers and the stick are analogue).
static constexpr int kControlBit[bindings::kLeftTrigger] = {B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y, B_START, B_C, B_Z};

// What the player's keyboard, mouse and joystick bindings say now. The pad counts as plugged in while anything that
// could drive it is there: a bound key or mouse button, or one of the player's joysticks.
static PadState host_pad(int player) {
    using bindings::Source;
    const bindings::Map& map = binding_map();
    const joysticks::Joystick* joystick = joysticks::of_player(map, player);
    PadState pad;
    int amount[bindings::kControlCount] = {};   // 0..32768
    for (int control = 0; control < bindings::kControlCount; ++control)
        for (const Source& source : map.player[player].source[control]) {
            int value = 0;
            if (source.kind == Source::kKey || source.kind == Source::kMouseButton) {
                pad.connected = true;
                value = (source.kind == Source::kKey ? g_heldKeys : g_heldButtons).count(source.code) ? 32767 : 0;
            } else if (source.kind != Source::kNone) {
                if (joystick) pad.connected = true;
                value = joysticks::value(source, joystick);
            }
            amount[control] = std::max(amount[control], value);
        }
    for (int control = 0; control < bindings::kLeftTrigger; ++control)
        if (amount[control] > 16000) pad.buttons &= ~(1u << kControlBit[control]);
    pad.trigger[0] = (uint8_t)std::min(255, amount[bindings::kRightTrigger] / 128);
    pad.trigger[1] = (uint8_t)std::min(255, amount[bindings::kLeftTrigger] / 128);
    auto stick = [&](int negative, int positive) {
        return (uint8_t)std::clamp(0x80 + (amount[positive] - amount[negative]) / 256, 0, 255);
    };
    pad.axis[0] = stick(bindings::kStickLeft, bindings::kStickRight);
    pad.axis[1] = stick(bindings::kStickUp, bindings::kStickDown);
    return pad;
}

// Scripted presses for automated tests: "frame:button,...", each held for six frames.
static std::vector<std::pair<uint64_t, int>> parse_presses(const char* text) {
    std::vector<std::pair<uint64_t, int>> script;
    for (const char* q = text; q && *q;) {
        char* e;
        const uint64_t frame = strtoull(q, &e, 10);
        if (*e != ':') break;
        const int button = (int)strtol(e + 1, &e, 10);
        script.push_back({frame, button});
        q = *e ? e + 1 : e;
    }
    return script;
}
// The frame scripted, random and replayed input goes by. VS2_INPUT_PER_PICTURE=1: pictures drawn instead of frames shown,
// so that builds whose loading takes a different number of frames get the same input at the same point of the game.
static uint64_t input_frame() {
    static const bool perPicture = getenv("VS2_INPUT_PER_PICTURE") != nullptr;
    return perPicture ? g_pictures : g_frames;
}
static uint32_t scripted(const std::vector<std::pair<uint64_t, int>>& script) {
    uint32_t pressed = 0;
    for (const auto& [frame, button] : script)
        if (input_frame() >= frame && input_frame() < frame + 6) pressed |= 1u << button;
    return pressed;
}

void input_update() {
    // Deterministic runs (VS2_FAST: benchmarks, the oracle, the rewrite checker)
    // take only scripted input: a controller left connected to the machine must
    // not leak into them.
    static const bool hostInput = getenv("VS2_FAST") == nullptr;
    PadState pads[2];
    if (hostInput)
        for (int player = 0; player < 2; ++player) pads[player] = host_pad(player);
    pads[0].connected = true;
    // VS2_PRESS for port A, VS2_PRESS_P2 for port B (setting it plugs that pad in)
    static const auto script = parse_presses(getenv("VS2_PRESS")), script2 = parse_presses(getenv("VS2_PRESS_P2"));
    if (!script2.empty()) {
        pads[1].connected = true;
        pads[1].buttons &= ~scripted(script2);
    }
    uint32_t pressed = scripted(script);
    pressed |= card_autopilot_buttons();
    game::rewrite_check_frame(g_frames);
    // VS2_CHEAT_WIN=1 (testing): four goals every 30 seconds and a fast match clock, so that automated sessions win
    // their matches and reach the final, the ending and the credits; =2: only the clock (ties, golden goals, shoot-outs)
    static const int win = getenv("VS2_CHEAT_WIN") ? atoi(getenv("VS2_CHEAT_WIN")) : 0;
    if (win && input_frame() % 300 == 0) {
        if (win == 1 && input_frame() % 1800 == 0) game::g_cheatGoalsPending = 4;
        game::g_cheatClockPending = 1200;
    }
    // automated exploration (testing): deterministic pseudo-random button presses
    static const long rseed = getenv("VS2_RANDOM_INPUT") ? atol(getenv("VS2_RANDOM_INPUT")) : 0;
    static const uint64_t randomFrom = getenv("VS2_RANDOM_FROM") ? strtoull(getenv("VS2_RANDOM_FROM"), nullptr, 10) : 1500;
    if (rseed && input_frame() > randomFrom) {
        static uint32_t st = (uint32_t)rseed * 2654435761u, cur = 0;
        static uint64_t until = 0;
        if (input_frame() >= until) {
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
            until = input_frame() + 8 + ((st >> 8) % 24);
        }
        if (input_frame() + 4 < until) pressed |= cur;
    }
    // Replay of a journal (VS2_REPLAY_INPUT) replaces every other source.
    static const char* replayPath = getenv("VS2_REPLAY_INPUT");
    if (replayPath) {
        struct Change {
            uint64_t frame;
            int port;
            PadState pad;
        };
        static std::vector<Change> changes;
        static size_t pos = 0;
        static bool loaded = false;
        if (!loaded) {
            loaded = true;
            if (FILE* f = std::fopen(replayPath, "r")) {
                unsigned long long frame;
                unsigned connected = 1, b, r, l, x, y;
                char line[128];
                while (std::fgets(line, sizeof line, f)) {   // the "rtc" line is read by input_replay_setup
                    const int port = std::strncmp(line, "p2 ", 3) == 0 ? 1 : 0;
                    if (port == 0 ? std::sscanf(line, "%llx %x %x %x %x %x", &frame, &b, &r, &l, &x, &y) == 6
                                  : std::sscanf(line, "p2 %llx %x %x %x %x %x %x", &frame, &connected, &b, &r, &l, &x, &y) == 7)
                        changes.push_back({frame, port, {port == 0 || connected, b, {(uint8_t)r, (uint8_t)l}, {(uint8_t)x, (uint8_t)y}}});
                }
                std::fclose(f);
            }
        }
        for (; pos < changes.size() && changes[pos].frame <= input_frame(); ++pos) g_pads[changes[pos].port] = changes[pos].pad;
        return;
    }
    pads[0].buttons &= ~pressed;
    for (int port = 0; port < 2; ++port) g_pads[port] = pads[port];
    if (hostInput) {   // deterministic (VS2_FAST) runs are scripted and need no journal
        if (!g_journal) {
            const std::string d = journal_dir();
            std::error_code ec;
            std::filesystem::copy_file(g_vmuPath.empty() ? d + "/vmu_a1.bin" : g_vmuPath, d + "/input_last.vmu",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            g_journal = std::fopen((d + "/input_last.jnl").c_str(), "w");
            if (g_journal) std::fprintf(g_journal, "rtc %.6f\n", aica_rtc_base());
        }
        for (int port = 0; g_journal && port < 2; ++port) {
            const PadState& pad = g_pads[port];
            if (pad == g_journalled[port]) continue;
            g_journalled[port] = pad;
            if (port == 1) std::fprintf(g_journal, "p2 ");
            std::fprintf(g_journal, "%llx ", (unsigned long long)g_frames);
            if (port == 1) std::fprintf(g_journal, "%x ", pad.connected ? 1u : 0u);
            std::fprintf(g_journal, "%x %x %x %x %x\n", pad.buttons, pad.trigger[0], pad.trigger[1], pad.axis[0], pad.axis[1]);
            std::fflush(g_journal);
        }
    }
}

void input_handle_event(const SDL_Event& ev) {
    switch (ev.type) {
        case SDL_KEYDOWN: g_heldKeys.insert(ev.key.keysym.sym); break;
        case SDL_KEYUP: g_heldKeys.erase(ev.key.keysym.sym); break;
        case SDL_MOUSEBUTTONDOWN: g_heldButtons.insert(ev.button.button); break;
        case SDL_MOUSEBUTTONUP: g_heldButtons.erase(ev.button.button); break;
        default: joysticks::handle_event(ev);
    }
}

}  // namespace vs2
