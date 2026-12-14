#include "bindings.h"

#include <SDL2/SDL.h>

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
    static const char* const kIds[kControlCount] = {"up", "down", "left", "right", "a", "b", "x",
                                                    "y",  "start", "c",   "z",     "left_trigger", "right_trigger"};
    return control >= 0 && control < kControlCount ? kIds[control] : "";
}

const char* device_id(int device) {
    static const char* const kIds[kDeviceCount] = {"keyboard", "mouse", "pad"};
    return device >= 0 && device < kDeviceCount ? kIds[device] : "";
}

Map defaults() {
    Map map;
    auto key = [&](int control, SDL_Keycode code) { map.source[control][kKeyboard] = {Source::kKey, (int)code, 1}; };
    auto button = [&](int control, SDL_GameControllerButton b) { map.source[control][kPad] = {Source::kPadButton, (int)b, 1}; };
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
    button(kUp, SDL_CONTROLLER_BUTTON_DPAD_UP);
    button(kDown, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    button(kLeft, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    button(kRight, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    button(kA, SDL_CONTROLLER_BUTTON_A);
    button(kB, SDL_CONTROLLER_BUTTON_B);
    button(kX, SDL_CONTROLLER_BUTTON_X);
    button(kY, SDL_CONTROLLER_BUTTON_Y);
    button(kStart, SDL_CONTROLLER_BUTTON_START);
    map.source[kLeftTrigger][kPad] = {Source::kPadAxis, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1};
    map.source[kRightTrigger][kPad] = {Source::kPadAxis, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1};
    return map;
}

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
        return code == SDLK_UNKNOWN ? Source{} : Source{Source::kKey, (int)code, 1};
    }
    if (kind == "mouse") {
        const int button = atoi(name.c_str());
        return button > 0 ? Source{Source::kMouseButton, button, 1} : Source{};
    }
    if (kind == "button") {
        const SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(name.c_str());
        return b == SDL_CONTROLLER_BUTTON_INVALID ? Source{} : Source{Source::kPadButton, (int)b, 1};
    }
    if (kind == "axis") {
        const int direction = name.back() == '-' ? -1 : 1;
        if (name.back() == '-' || name.back() == '+') name.pop_back();
        const SDL_GameControllerAxis axis = SDL_GameControllerGetAxisFromString(name.c_str());
        return axis == SDL_CONTROLLER_AXIS_INVALID ? Source{} : Source{Source::kPadAxis, (int)axis, direction};
    }
    return {};
}

static std::string setting_key(int control, int device) {
    return std::string("bind.") + control_id(control) + '.' + device_id(device);
}

Map from_settings(const Settings& settings) {
    Map map = defaults();
    for (int control = 0; control < kControlCount; ++control)
        for (int device = 0; device < kDeviceCount; ++device) {
            const auto it = settings.find(setting_key(control, device));
            if (it != settings.end()) map.source[control][device] = from_text(it->second);   // "none" unbinds
        }
    return map;
}

void to_settings(const Map& map, Settings& settings) {
    for (int control = 0; control < kControlCount; ++control)
        for (int device = 0; device < kDeviceCount; ++device)
            settings[setting_key(control, device)] = to_text(map.source[control][device]);
}

}  // namespace vs2::bindings
