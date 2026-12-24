// Calls the checker makes on its own, between two calls of the game: rewrite_check.cpp compares them, the scripts of
// VS2_CHECK_CALLS (rewrite_check.cpp) and VS2_CHECK_FUZZ (rewrite_fuzz.cpp) choose them.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "sh4ctx.h"

namespace vs2::game {

enum class Trial {
    Same,
    Different,
    NotComparable,     // reads hardware, or the function has no comparison
    OriginalAbandoned, // the original does not survive these arguments (or waits, or loops)
    RewriteAbandoned,  // the original does, the rewrite does not
};
struct TrialResult {
    Trial outcome;
    std::string detail;
    bool usedDevices;   // the original reached beyond main memory
    int signal;         // that abandon_trial ended it with, or 0
};

// Calls the function at `address` after `prepare` has set registers and memory, compares the rewrite with the original
// and puts the machine back as it was.
TrialResult try_call(uint32_t address, const std::function<void()>& prepare);

// From a signal handler: ends the running call, which hangs or crashed the program.
[[noreturn]] void abandon_trial(int signal);

// VS2_CHECK_FUZZ: called at every entry of a rewrite during checked play; outermost: not inside a comparison.
void fuzz_observe(const char* name, bool outermost);

}  // namespace vs2::game
