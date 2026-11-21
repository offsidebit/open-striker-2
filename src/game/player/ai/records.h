// Record layouts shared by the player and AI code.
//
// A player record points (+0xD00) to its AI record, whose first word points back to the player. Offsets are written
// out so they can be matched against the original code; names are neutral where the meaning is not known.
#pragma once
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player::layout {

// Game functions called from several files.
constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(ai, mode s8, value u16, x, z)
constexpr uint32_t kMoveTo = 0x0C0C86E4;        // player_move_to(ai, mode, value, flag, x, z): r7 reaches 0C0C8F74
constexpr uint32_t kCanMove = 0x0C0BC5A0;       // player_can_move(ai) -> nonzero when the player may move

// Fields of a player record.
class PlayerRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // +0x0C (s8): the player's slot in its team.
    int8_t team_slot() const { return load<int8_t>(at(0x0C)); }
    // +0x0E (s8): the player's side, index into MatchContext::team.
    int8_t side() const { return load<int8_t>(at(0x0E)); }
    // +0x2C: word handed to the target setter as its "value" (a 16-bit heading or tag).
    uint32_t word_0x2c() const { return load<uint32_t>(at(0x2C)); }
    // +0x53 (u8): flag bits.
    uint8_t flags_0x53() const { return load<uint8_t>(at(0x53)); }
    // +0x470 / +0x478: position (x, z).
    float x() const { return load<float>(at(0x470)); }
    float z() const { return load<float>(at(0x478)); }
    // +0xD00: the AI record.
    uint32_t ai() const { return load<uint32_t>(at(0xD00)); }
};

// Fields of a team record (MatchContext::team).
class TeamRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // +0xC0 (s8): 0 or 1, selects between the two variants of several AI routines.
    int8_t list_flag() const { return load<int8_t>(at(0xC0)); }
    // +0x308: a team slot number compared with PlayerRecord::team_slot.
    uint32_t slot_0x308() const { return load<uint32_t>(at(0x308)); }
};

// Words of the match context (see also context.h).
constexpr uint32_t kCtxBallRecord = 0x14;    // pointer: record whose byte +126 is a player number (-2 for none)
constexpr uint32_t kCtxClockRecord = 0x34;   // pointer: match clock record
constexpr uint32_t kCtxControllers = 0x54;   // inline array, indexed by side, of controller record pointers

}  // namespace vs2::game::player::layout
