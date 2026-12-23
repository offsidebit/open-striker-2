// The weight of an action of kind 24. ai_action_weight has no value for that kind (outside phase 6): the original
// returns what is left in the first float argument register, the last float a step of the action pipeline worked with -
// usually the clock of an action, not always this player's. The game plays the action at that rate, so the value
// counts: every step that can be the last one before a weight is asked for stores its float with set_last_float.
#pragma once

#include "abi.h"

namespace vs2::game {

inline float g_lastFloat = 0.0f;

// When the calls go through the registers (checked against the originals, for one) the register itself is used.
inline void set_last_float(float value) {
    g_lastFloat = value;
    if (!g_rewritesRunDirectly) g_cpu.fr.f[4] = value;
}

inline float last_float() { return g_rewritesRunDirectly ? g_lastFloat : g_cpu.fr.f[4]; }

}  // namespace vs2::game
