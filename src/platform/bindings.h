// Host input bindings: what drives each control of the two Dreamcast pads (the game reads ports A and B), and the
// settings file they are kept in (<data>/config.ini, written by the launcher).
//
// A control has a few slots, and a slot holds any input of any device. Inputs of a joystick come in two forms:
//   - named ones ("button:a", "axis:lefttrigger+"), of whichever standard controller the player has been given
//     (joysticks.h: the first controller goes to player 1, the second to player 2). The defaults use these.
//   - raw ones ("joy:<guid>#<n>:hat:0:up"), of one particular joystick. The launcher records these when the user
//     presses something, so any button, hat or axis works, also those SDL's standard layout does not know.
#pragma once
#include <map>
#include <string>

namespace vs2::bindings {

constexpr int kPlayerCount = 2;
constexpr int kSlotCount = 3;

enum Control {
    kUp, kDown, kLeft, kRight, kA, kB, kX, kY, kStart, kC, kZ, kLeftTrigger, kRightTrigger,
    kStickUp, kStickDown, kStickLeft, kStickRight, kControlCount
};

struct Source {
    enum Kind { kNone, kKey, kMouseButton, kPadButton, kPadAxis, kJoyButton, kJoyAxis, kJoyHat };
    Kind kind = kNone;
    int code = 0;             // SDL_Keycode, mouse button, SDL_GameControllerButton / Axis, or a joystick's button, axis, hat
    int direction = 1;        // an axis: +1 or -1; a hat: SDL_HAT_UP, _RIGHT, _DOWN or _LEFT
    bool fullRange = false;   // a raw axis that rests at one end (a trigger) and travels towards `direction`
    std::string device = {};  // a raw joystick input: "<guid>#<n>", the n-th connected joystick of that model
    bool raw() const { return kind == kJoyButton || kind == kJoyAxis || kind == kJoyHat; }
    bool operator==(const Source& o) const {
        return kind == o.kind && code == o.code && direction == o.direction && fullRange == o.fullRange && device == o.device;
    }
};

struct PlayerMap {
    Source source[kControlCount][kSlotCount];
};
struct Map {
    PlayerMap player[kPlayerCount];
};

using Settings = std::map<std::string, std::string>;

std::string data_dir();                    // $XDG_DATA_HOME/vs2-native (or ~/.local/share/vs2-native)
std::string settings_path();               // <data>/config.ini
Settings load_settings(const std::string& path = settings_path());
bool save_settings(const Settings& settings, const std::string& path = settings_path());

const char* control_id(int control);       // "up", "a", "left_trigger": the name in the settings file
PlayerMap defaults(int player);            // both: the player's controller; player 1 also the keyboard
Map from_settings(const Settings& settings);   // what a setting does not name keeps its default
void to_settings(const Map& map, Settings& settings);
std::string to_text(const Source& source);     // "key:Z", "mouse:1", "button:a", "joy:<guid>#1:axis:5+", "none"
Source from_text(const std::string& text);

}  // namespace vs2::bindings
