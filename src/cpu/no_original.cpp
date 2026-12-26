// The game is native code only. The interpreter of the original program (original.cpp) is part of the checking build,
// vs2-check, which compares the rewrites with it.
#include <cstdio>
#include <cstdlib>
#include "rc_runtime.h"

namespace vs2 {

static const bool g_refused = [] {
    if (!std::getenv("VS2_CHECK_REWRITES") && !std::getenv("VS2_DISABLE_REWRITES")) return false;
    std::fprintf(stderr, "VS2_CHECK_REWRITES and VS2_DISABLE_REWRITES need the checking build: "
                         "cmake --build build --target vs2-check\n");
    std::exit(2);
}();

void run_original(Sh4Ctx*, uint32_t address) { sh4_fatal("no native code for this function", address); }

}  // namespace vs2
