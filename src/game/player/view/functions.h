// Functions of src/game/player/view that the rest of the game calls, by name: call::symbol(arguments), see GameFunction in
// abi.h. Grouped by the file that defines them.
#pragma once
#include <cstdint>

#include "abi.h"

// visibility.cpp
namespace vs2::game::player {
void update_visibility(ContextPointer context, uint32_t player);
}  // namespace vs2::game::player
namespace vs2::game::call {
inline constexpr GameFunction<0x0C0E0AC8, game::player::update_visibility> player_update_visibility{};
}  // namespace vs2::game::call
