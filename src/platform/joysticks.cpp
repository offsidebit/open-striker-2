#include "joysticks.h"

#include <algorithm>

namespace vs2::joysticks {
namespace {

std::vector<Joystick> g_joysticks;

template <class Taken>
int lowest_free(Taken taken) {
    int n = 1;
    while (std::any_of(g_joysticks.begin(), g_joysticks.end(), [&](const Joystick& j) { return taken(j, n); })) ++n;
    return n;
}

bool open(int index) {
    if (find(SDL_JoystickGetDeviceInstanceID(index))) return false;
    Joystick j;
    j.joystick = SDL_JoystickOpen(index);
    if (!j.joystick) return false;
    if (SDL_IsGameController(index)) j.controller = SDL_GameControllerOpen(index);
    j.instance = SDL_JoystickInstanceID(j.joystick);
    j.number = lowest_free([](const Joystick& other, int n) { return other.number == n; });
    char guid[64] = "";
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(j.joystick), guid, sizeof guid);
    const std::string model = std::string(guid) + '#';
    j.device = model + std::to_string(lowest_free([&](const Joystick& other, int n) { return other.device == model + std::to_string(n); }));
    const char* name = SDL_JoystickName(j.joystick);
    j.name = name ? name : "Joystick";
    const auto place = std::find_if(g_joysticks.begin(), g_joysticks.end(), [&](const Joystick& other) { return other.number > j.number; });
    g_joysticks.insert(place, j);
    return true;
}

void close(const Joystick& j) {
    if (j.controller) SDL_GameControllerClose(j.controller);
    SDL_JoystickClose(j.joystick);
}

// The first connected joystick that the player's raw bindings name.
const Joystick* named_by(const bindings::PlayerMap& player) {
    for (const auto& slots : player.source)
        for (const bindings::Source& source : slots)
            if (source.raw())
                if (const Joystick* j = find(source.device)) return j;
    return nullptr;
}

int directed(int value, int direction) { return std::max(0, direction < 0 ? -value : value); }

}  // namespace

bool handle_event(const SDL_Event& event) {
    if (event.type == SDL_JOYDEVICEADDED) return open(event.jdevice.which);
    if (event.type != SDL_JOYDEVICEREMOVED) return false;
    const auto it = std::find_if(g_joysticks.begin(), g_joysticks.end(), [&](const Joystick& j) { return j.instance == event.jdevice.which; });
    if (it == g_joysticks.end()) return false;
    close(*it);
    g_joysticks.erase(it);
    return true;
}

void open_all() {
    for (int i = 0; i < SDL_NumJoysticks(); ++i) open(i);
}

void close_all() {
    for (const Joystick& j : g_joysticks) close(j);
    g_joysticks.clear();
}

const std::vector<Joystick>& connected() { return g_joysticks; }

const Joystick* find(const std::string& device) {
    for (const Joystick& j : g_joysticks)
        if (j.device == device) return &j;
    return nullptr;
}

const Joystick* find(SDL_JoystickID instance) {
    for (const Joystick& j : g_joysticks)
        if (j.instance == instance) return &j;
    return nullptr;
}

const Joystick* of_player(const bindings::Map& map, int player) {
    const Joystick* named[bindings::kPlayerCount];
    for (int p = 0; p < bindings::kPlayerCount; ++p) named[p] = named_by(map.player[p]);
    if (named[player]) return named[player];
    int before = 0;   // players ahead of this one that also take the next free controller
    for (int p = 0; p < player; ++p) before += named[p] == nullptr;
    for (const Joystick& j : g_joysticks) {
        if (!j.controller || std::find(std::begin(named), std::end(named), &j) != std::end(named)) continue;
        if (before-- == 0) return &j;
    }
    return nullptr;
}

int value(const bindings::Source& source, const Joystick* playerJoystick) {
    using bindings::Source;
    if (source.kind == Source::kPadButton || source.kind == Source::kPadAxis) {
        if (!playerJoystick || !playerJoystick->controller) return 0;
        SDL_GameController* pad = playerJoystick->controller;
        if (source.kind == Source::kPadButton)
            return SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)source.code) ? 32767 : 0;
        return directed(SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)source.code), source.direction);
    }
    if (!source.raw()) return 0;
    const Joystick* j = find(source.device);
    if (!j) return 0;
    if (source.kind == Source::kJoyButton) return SDL_JoystickGetButton(j->joystick, source.code) ? 32767 : 0;
    if (source.kind == Source::kJoyHat) return (SDL_JoystickGetHat(j->joystick, source.code) & source.direction) ? 32767 : 0;
    const int axis = SDL_JoystickGetAxis(j->joystick, source.code);
    if (!source.fullRange) return directed(axis, source.direction);
    // Until the driver has reported it, a trigger reads 0, which would be half pressed.
    if (!SDL_JoystickGetAxisInitialState(j->joystick, source.code, nullptr)) return 0;
    return ((source.direction < 0 ? -axis - 1 : axis) + 32768) / 2;
}

}  // namespace vs2::joysticks
