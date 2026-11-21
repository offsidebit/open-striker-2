// Extra field accessors for the player, AI and ball code.
//
// Everything here was read off the original code; offsets are written out so they can be matched against it.
// Names are neutral where the meaning is not known.
#pragma once
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {

// The object the player code keeps in r14 while it runs (a match-wide context). It holds a few inline pointer arrays
// and pointers to larger records.
class MatchContext : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    explicit MatchContext(ContextPointer context) : GuestRecord(context.address) {}

    // +0x04: pointer to the world record (its word at +0x38A8 is a player/owner id).
    uint32_t world() const { return load<uint32_t>(at(0x04)); }
    // +0x08: pointer to the match state record (state code at +4, an owner id at +0x50).
    uint32_t state() const { return load<uint32_t>(at(0x08)); }
    // +0x38: base pointer of an array of object pointers indexed by a player's 16-bit slot number.
    uint32_t object_array() const { return load<uint32_t>(at(0x38)); }
    // +0x4C: inline array of team record pointers, indexed by a player's team byte (+0x0C).
    uint32_t team(int32_t index) const { return load<uint32_t>(at(0x4C + 4 * index)); }
    // +0xC4: inline array of player record pointers.
    uint32_t player(int32_t index) const { return load<uint32_t>(at(0xC4 + 4 * index)); }
};

// The float with the given bit pattern. The game's float constants are single-precision values that a decimal
// literal does not always reproduce, so they are written as bits.
inline float float_from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// Offsets inside a team record.
constexpr uint32_t kTeamListFlag = 0xC0;  // byte: 0 or 1, selects which of the two event lists belongs to the team

// The two player event lists: a byte count followed (4 bytes later) by 0x14-byte entries whose word at +4 is a player
// index.
constexpr uint32_t kEventListA = 0x0C2C034C;
constexpr uint32_t kEventListB = 0x0C2C042C;
constexpr uint32_t kEventListEntries = 4;      // entries start at list + 4
constexpr uint32_t kEventEntrySize = 0x14;
constexpr int32_t kEventListMax = 10;

// Further fields of a player record.
constexpr uint32_t kPlayerTeamIndex = 0x0C;  // byte, index into MatchContext::team

}  // namespace vs2::game::player
