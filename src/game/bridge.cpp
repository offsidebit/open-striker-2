// The entry policy of the host records (see bridge.h).
#include "bridge.h"

#include <cstdio>
#include <cstdlib>

namespace vs2::game {
namespace {

bool env_set(const char* name) {
    const char* value = std::getenv(name);
    return value && *value && std::strcmp(value, "0") != 0;
}

const bool g_refreshEveryEntry = env_set("VS2_CHECK_REWRITES") || env_set("VS2_DISABLE_REWRITES");
const bool g_audit = env_set("VS2_BRIDGE_AUDIT") || env_set("VS2_CAMERA_AUDIT");

}  // namespace

bool bridge_refresh_every_entry() { return g_refreshEveryEntry; }
bool bridge_audit() { return g_audit; }

void bridge_report(const char* block, const char* field, const char* who) {
    std::fprintf(stderr, "[bridge] %s: %s changed outside its owner's code before %s (frame %llu)\n", block,
                 field, who, static_cast<unsigned long long>(::vs2::g_frames));
}

}  // namespace vs2::game
