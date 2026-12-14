// The stadium's own fixed records (see stadium_state.h).
#include "stadium/stadium_state.h"

namespace vs2::game::stadium {
namespace {

SectionFlags g_sectionFlags;
uint64_t g_sectionFlagsFrame = ~uint64_t{0};
PullBack g_pullBack;
bool g_pullBackLoaded = false;

}  // namespace

SectionFlags& section_flags(const char* who) {
    return bridge_enter_per_frame(g_sectionFlags, g_sectionFlagsFrame, "section flags", who);
}

PullBack& pull_back(const char* who) { return bridge_enter(g_pullBack, g_pullBackLoaded, "pull-back vector", who); }

}  // namespace vs2::game::stadium
