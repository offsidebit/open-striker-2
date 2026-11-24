// Development cheats, requested from the host window and applied by the native game code on the next frame that
// has the match in hand. All idle (zero) unless the player asks: scripted runs and the frame-hash gate never set
// them, so they change nothing the checker or the gate compares.
#pragma once
#include <atomic>
#include <cstdint>

namespace vs2::game {

// Goals still to be added to the first side (the player) of the running match. F9 adds 4.
extern std::atomic<int> g_cheatGoalsPending;

// Frames to take off the match clock (the time left). F10 takes 10 seconds (600 frames).
extern std::atomic<int> g_cheatClockPending;

}  // namespace vs2::game
