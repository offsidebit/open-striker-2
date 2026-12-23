#include "bindings.h"

#include <SDL2/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace vs2::bindings {

std::string data_dir() {
    const char* x = getenv("XDG_DATA_HOME");
    return (x ? std::string(x) : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share") + "/vs2-native";
}

std::string settings_path() { return data_dir() + "/config.ini"; }

Settings load_settings(const std::string& path) {
    Settings settings;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        settings[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return settings;
}

bool save_settings(const Settings& settings, const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    out << "# Virtua Striker 2 native: launcher options and controls\n";
    for (const auto& [key, value] : settings) out << key << '=' << value << '\n';
    return bool(out);
}

const char* control_id(int control) {
    static const char* const kIds[kControlCount] = {"up", "down", "left", "right", "a", "b", "x", "y", "start", "c", "z",
                                                    "left_trigger", "right_trigger",
                                                    "stick_up", "stick_down", "stick_left", "stick_right"};
    return control >= 0 && control < kControlCount ? kIds[control] : "";
}

PlayerMap defaults(int player) {
    PlayerMap map;
    int slot = 0;
    auto key = [&](int control, SDL_Keycode code) { map.source[control][slot] = {Source::kKey, (int)code}; };
    auto button = [&](int control, SDL_GameControllerButton b) { map.source[control][slot] = {Source::kPadButton, (int)b}; };
    auto axis = [&](int control, SDL_GameControllerAxis a, int direction) {
        map.source[control][slot] = {Source::kPadAxis, (int)a, direction};
    };
    if (player == 0) {
        key(kUp, SDLK_UP);
        key(kDown, SDLK_DOWN);
        key(kLeft, SDLK_LEFT);
        key(kRight, SDLK_RIGHT);
        key(kA, SDLK_z);
        key(kB, SDLK_x);
        key(kX, SDLK_a);
        key(kY, SDLK_s);
        key(kStart, SDLK_RETURN);
        key(kC, SDLK_c);
        key(kZ, SDLK_d);
        key(kLeftTrigger, SDLK_q);
        key(kRightTrigger, SDLK_w);
        slot = 1;
    }
    button(kUp, SDL_CONTROLLER_BUTTON_DPAD_UP);
    button(kDown, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    button(kLeft, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    button(kRight, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    button(kA, SDL_CONTROLLER_BUTTON_A);
    button(kB, SDL_CONTROLLER_BUTTON_B);
    button(kX, SDL_CONTROLLER_BUTTON_X);
    button(kY, SDL_CONTROLLER_BUTTON_Y);
    button(kStart, SDL_CONTROLLER_BUTTON_START);
    axis(kLeftTrigger, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1);
    axis(kRightTrigger, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1);
    axis(kStickUp, SDL_CONTROLLER_AXIS_LEFTY, -1);
    axis(kStickDown, SDL_CONTROLLER_AXIS_LEFTY, 1);
    axis(kStickLeft, SDL_CONTROLLER_AXIS_LEFTX, -1);
    axis(kStickRight, SDL_CONTROLLER_AXIS_LEFTX, 1);
    return map;
}

namespace {
struct HatName {
    int direction;
    const char* name;
};
constexpr HatName kHatNames[] = {{SDL_HAT_UP, "up"}, {SDL_HAT_DOWN, "down"}, {SDL_HAT_LEFT, "left"}, {SDL_HAT_RIGHT, "right"}};

// "button:3", "axis:1-", "axis:5+full", "hat:0:up": the part of a raw binding after its device.
std::string raw_text(const Source& source) {
    const std::string code = std::to_string(source.code);
    if (source.kind == Source::kJoyButton) return "button:" + code;
    if (source.kind == Source::kJoyAxis) return "axis:" + code + (source.direction < 0 ? '-' : '+') + (source.fullRange ? "full" : "");
    for (const HatName& hat : kHatNames)
        if (hat.direction == source.direction) return "hat:" + code + ':' + hat.name;
    return "";
}

Source raw_from_text(const std::string& device, const std::string& text) {
    int code = 0;
    char rest[16] = "";
    if (std::sscanf(text.c_str(), "button:%d", &code) == 1) return {Source::kJoyButton, code, 1, false, device};
    if (std::sscanf(text.c_str(), "axis:%d%15s", &code, rest) == 2 && (rest[0] == '+' || rest[0] == '-'))
        return {Source::kJoyAxis, code, rest[0] == '-' ? -1 : 1, std::string(rest + 1) == "full", device};
    if (std::sscanf(text.c_str(), "hat:%d:%15s", &code, rest) == 2)
        for (const HatName& hat : kHatNames)
            if (std::string(rest) == hat.name) return {Source::kJoyHat, code, hat.direction, false, device};
    return {};
}
}  // namespace

std::string to_text(const Source& source) {
    switch (source.kind) {
        case Source::kKey: return std::string("key:") + SDL_GetKeyName((SDL_Keycode)source.code);
        case Source::kMouseButton: return "mouse:" + std::to_string(source.code);
        case Source::kPadButton: {
            const char* name = SDL_GameControllerGetStringForButton((SDL_GameControllerButton)source.code);
            return std::string("button:") + (name ? name : "");
        }
        case Source::kPadAxis: {
            const char* name = SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)source.code);
            return std::string("axis:") + (name ? name : "") + (source.direction < 0 ? '-' : '+');
        }
        case Source::kJoyButton:
        case Source::kJoyAxis:
        case Source::kJoyHat: return "joy:" + source.device + ':' + raw_text(source);
        case Source::kNone: break;
    }
    return "none";
}

Source from_text(const std::string& text) {
    const size_t colon = text.find(':');
    if (colon == std::string::npos) return {};
    const std::string kind = text.substr(0, colon);
    std::string name = text.substr(colon + 1);
    if (name.empty()) return {};
    if (kind == "key") {
        const SDL_Keycode code = SDL_GetKeyFromName(name.c_str());
        return code == SDLK_UNKNOWN ? Source{} : Source{Source::kKey, (int)code};
    }
    if (kind == "mouse") {
        const int button = atoi(name.c_str());
        return button > 0 ? Source{Source::kMouseButton, button} : Source{};
    }
    if (kind == "button") {
        const SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(name.c_str());
        return b == SDL_CONTROLLER_BUTTON_INVALID ? Source{} : Source{Source::kPadButton, (int)b};
    }
    if (kind == "axis") {
        const int direction = name.back() == '-' ? -1 : 1;
        if (name.back() == '-' || name.back() == '+') name.pop_back();
        const SDL_GameControllerAxis axis = SDL_GameControllerGetAxisFromString(name.c_str());
        return axis == SDL_CONTROLLER_AXIS_INVALID ? Source{} : Source{Source::kPadAxis, (int)axis, direction};
    }
    if (kind == "joy") {
        const size_t end = name.find(':');
        return end == std::string::npos ? Source{} : raw_from_text(name.substr(0, end), name.substr(end + 1));
    }
    return {};
}

static std::string setting_key(int player, int control, int slot) {
    return "bind.p" + std::to_string(player + 1) + '.' + control_id(control) + '.' + std::to_string(slot + 1);
}

// Files written before there were two players: one source per device, "bind.<control>.<device>", all for player 1.
static constexpr const char* kOldDevices[kSlotCount] = {"keyboard", "pad", "mouse"};
static std::string old_setting_key(int control, int slot) { return std::string("bind.") + control_id(control) + '.' + kOldDevices[slot]; }

Map from_settings(const Settings& settings) {
    Map map;
    for (int player = 0; player < kPlayerCount; ++player) {
        map.player[player] = defaults(player);
        for (int control = 0; control < kControlCount; ++control)
            for (int slot = 0; slot < kSlotCount; ++slot) {
                auto it = settings.find(setting_key(player, control, slot));
                if (it == settings.end() && player == 0) it = settings.find(old_setting_key(control, slot));
                if (it != settings.end()) map.player[player].source[control][slot] = from_text(it->second);   // "none" unbinds
            }
    }
    return map;
}

void to_settings(const Map& map, Settings& settings) {
    for (int control = 0; control < kControlCount; ++control)
        for (int slot = 0; slot < kSlotCount; ++slot) {
            settings.erase(old_setting_key(control, slot));
            for (int player = 0; player < kPlayerCount; ++player)
                settings[setting_key(player, control, slot)] = to_text(map.player[player].source[control][slot]);
        }
}

}  // namespace vs2::bindings
