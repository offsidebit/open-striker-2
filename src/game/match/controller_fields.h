// Fields of the match controller (the context object of the match code) that point at the records it owns. Most of
// them point into the controller's own block (match_setup binds them); names follow the function that resets each.
#pragma once
#include <cstdint>

namespace vs2::game::match::controller_fields {

constexpr uint32_t kEventRing = 4;       // match_event_log_init
constexpr uint32_t kPlayBlock = 8;       // player_reset_motion_block; words +44/+48: a side (0/1) picked at setup, the other
constexpr uint32_t kMatchRecord = 12;    // the match record (match_record.h)
constexpr uint32_t kActionState = 16;    // player_init_action_state
constexpr uint32_t kSlotTable = 20;      // util_clear_slot_table
constexpr uint32_t kFlaggedState = 24;   // slot_reset_state_flagged; bytes +8/+9: the two sides' team indices
constexpr uint32_t kMotionRecord = 28;   // player_reset_motion
constexpr uint32_t kStateRecord = 32;    // engine_reset_state_record
constexpr uint32_t kDisplay = 36;        // the HUD display record
constexpr uint32_t kObjectPair = 40;     // object_pair_reset
constexpr uint32_t kSelectionB = 44;     // match_reset_team_selection_b
constexpr uint32_t kSelectionA = 48;     // match_reset_team_selection_a
constexpr uint32_t kMatchState = 52;     // the match state
constexpr uint32_t kTeamSides = 76;      // two pointers: team_init_side; words +4..+44 list the team's object indices
constexpr uint32_t kTeamLeaders = 84;    // two pointers: player_clear_state_record
constexpr uint32_t kStepHandles = 100;   // two pointers: player_init_step_handle
constexpr uint32_t kSlotRecords = 108;   // 22 pointers: player_bind_slot_record
constexpr uint32_t kObjects = 196;       // 26 pointers to the match objects, the 22 players first

constexpr uint32_t kObjectSlotRecord = 3328;    // match object: pointer to its slot record

}  // namespace vs2::game::match::controller_fields
