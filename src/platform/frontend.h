// The SDL frontend's modules (main.cpp, input.cpp, diagnostics.cpp, png.cpp).
#pragma once
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

union SDL_Event;

namespace vs2 {

// input.cpp: host keyboard and joysticks, scripted test input -> the two Dreamcast pads
void input_handle_event(const SDL_Event& event);
void input_journal_keep(const std::string& tag);
void input_replay_setup();   // before boot: the RTC base of a replayed journal (VS2_REPLAY_INPUT)   // copy input_last.jnl/.vmu to input_<tag>.*
void input_update();   // once per frame, before the game reads the pads

// hardware side of the pads (src/hw/holly.cpp; the pads themselves are g_pads in dc.h)
uint32_t card_autopilot_buttons();       // presses that answer the boot-time memory-card screens

// diagnostics.cpp: VS2_BENCH, VS2_FRAMETIMES, VS2_PROFILE
void bench_frame();
void frametimes_frame(std::chrono::steady_clock::time_point swapStart);
void profiler_start();
void profiler_dump();

// png.cpp
void write_png(const std::string& path, const std::vector<uint8_t>& rgb, int w, int h);

}  // namespace vs2
