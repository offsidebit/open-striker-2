// Extra match-context accessors for the player code (MatchContext itself is in fields.h).
#pragma once
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// Words of the match context (the object the player code keeps in r14).
constexpr uint32_t kCtxOptions = 0x0C;      // pointer: record of match options and per-slot flags
constexpr uint32_t kCtxControlRecord = 0x18;  // pointer: the match control record (event state +10, pause flag,
                                              // per-controller action bytes, kick-off queue)
constexpr uint32_t kCtxTeams = 0x4C;        // inline array of team record pointers
constexpr uint32_t kCtxPlayers = 0xC4;      // inline array of player record pointers
constexpr uint32_t kCtxModeRecord = 0x24;   // pointer: record whose byte +2 is a match mode
constexpr uint32_t kCtxClock = 0x34;        // pointer: record with a 16-bit tick at +8
constexpr uint32_t kCtxObjects = 0x38;      // pointer: array of object pointers

inline uint32_t context_word(ContextPointer context, uint32_t offset) {
    return load<uint32_t>(context.address + offset);
}

}  // namespace vs2::game::player
