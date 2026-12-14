// The replay camera's own globals (see replay_state.h).
#include "camera/replay_state.h"

namespace vs2::game::camera {
namespace {

SavedViewBlock g_savedView;
WalkBlock g_walk;
OffsideBlock g_offside;
bool g_savedViewLoaded = false, g_walkLoaded = false, g_offsideLoaded = false;

}  // namespace

SavedViewBlock& saved_view_block(const char* who) {
    return bridge_enter(g_savedView, g_savedViewLoaded, "saved view", who);
}
WalkBlock& walk_block(const char* who) { return bridge_enter(g_walk, g_walkLoaded, "walk", who); }
OffsideBlock& offside_block(const char* who) { return bridge_enter(g_offside, g_offsideLoaded, "offside view", who); }

}  // namespace vs2::game::camera
