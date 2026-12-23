// The joysticks connected to the machine, kept up to date from SDL's device events. The game and the launcher share
// this so that both give a joystick the same name and the same player.
#pragma once
#include <SDL2/SDL.h>

#include <string>
#include <vector>

#include "bindings.h"

namespace vs2::joysticks {

struct Joystick {
    SDL_Joystick* joystick = nullptr;
    SDL_GameController* controller = nullptr;   // null when SDL knows no standard layout for it
    SDL_JoystickID instance = -1;
    int number = 0;       // 1, 2...: the lowest number that was free when it was connected
    std::string device;   // "<guid>#<n>": how a raw binding names it (bindings::Source::device)
    std::string name;
};

// Opens / closes joysticks on SDL_JOYDEVICEADDED / SDL_JOYDEVICEREMOVED; true when the list changed. SDL also sends
// an "added" event for every joystick that is there at start.
bool handle_event(const SDL_Event& event);
void open_all();    // opens those connected now (after close_all)
void close_all();

const std::vector<Joystick>& connected();   // in the order of their numbers
const Joystick* find(const std::string& device);
const Joystick* find(SDL_JoystickID instance);

// The joystick a player has for the named inputs ("button:a"): the connected one that their raw bindings name, else
// the next standard controller no player names, in order. Null when there is none.
const Joystick* of_player(const bindings::Map& map, int player);

// How far an input is pressed, 0..32767 (32768 for an axis at its negative end). Keys and mouse buttons are 0 here.
int value(const bindings::Source& source, const Joystick* playerJoystick);

}  // namespace vs2::joysticks
