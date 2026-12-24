// Development cheats, requested from the host window and applied by the native game code on the next frame that
// has the match in hand. All idle (zero) unless the player asks: scripted runs and the frame-hash gate never set
// them, so they change nothing the checker or the gate compares.
#pragma once
#include <atomic>
#include <cstdint>

namespace vs2::game {

// Goals still to be added to the first side (the player) of the running match. F9 adds 4.
// Inline: the frontend sets
// them, so the definition has to exist in every build that includes this header.
inline std::atomic<int> g_cheatGoalsPending{0};

// Frames to take off the match clock (the time left). F10 takes 10 seconds (600 frames).
inline std::atomic<int> g_cheatClockPending{0};

// Called every frame: starts the comparison with the originals at VS2_CHECK_FROM (rewrite_check.cpp).
void rewrite_check_frame(uint64_t frame);

}  // namespace vs2::game
