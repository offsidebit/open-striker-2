// Host input bindings: which key, mouse button and controller input drives each Dreamcast control, and the
// settings file they are kept in (<data>/config.ini, written by the launcher).
#pragma once
#include <map>
#include <string>

namespace vs2::bindings {

enum Control { kUp, kDown, kLeft, kRight, kA, kB, kX, kY, kStart, kC, kZ, kLeftTrigger, kRightTrigger, kControlCount };
enum Device { kKeyboard, kMouse, kPad, kDeviceCount };

struct Source {
    enum Kind { kNone, kKey, kMouseButton, kPadButton, kPadAxis };
    Kind kind = kNone;
    int code = 0;        // SDL_Keycode, mouse button number, SDL_GameControllerButton or SDL_GameControllerAxis
    int direction = 1;   // an axis: +1 or -1
    bool operator==(const Source& o) const { return kind == o.kind && code == o.code && direction == o.direction; }
};

// One source per device for every control.
struct Map {
    Source source[kControlCount][kDeviceCount];
};

using Settings = std::map<std::string, std::string>;

std::string data_dir();                    // $XDG_DATA_HOME/vs2-native (or ~/.local/share/vs2-native)
std::string settings_path();               // <data>/config.ini
Settings load_settings(const std::string& path = settings_path());
bool save_settings(const Settings& settings, const std::string& path = settings_path());

const char* control_id(int control);       // "up", "a", "left_trigger": the name in the settings file
const char* device_id(int device);         // "keyboard", "mouse", "pad"
Map defaults();
Map from_settings(const Settings& settings);   // what a setting does not name keeps its default
void to_settings(const Map& map, Settings& settings);
std::string to_text(const Source& source);     // "key:Z", "mouse:1", "button:a", "axis:lefttrigger+", "none"
Source from_text(const std::string& text);

}  // namespace vs2::bindings
