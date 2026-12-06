// The model drawer's sub-drawers for texture ids -3 (vertex colours) and -2 (bump mapping), model_sub_drawers.cpp.
// They are entered with the drawer's register protocol (model_drawer.cpp, hand_over_to_sub_drawer) and are
// register-level: the drawer calls them natively with its state in the CPU registers.
#pragma once
#include "abi.h"

namespace vs2::game::gfx {

ExitsThroughPc model_subdrawer_vertex_colour(Sh4Ctx& cpu);   // 0C03FB80 (jumps to a hook when one is set)
void model_subdrawer_bump(Sh4Ctx& cpu);                      // 0C0406E0

}  // namespace vs2::game::gfx
