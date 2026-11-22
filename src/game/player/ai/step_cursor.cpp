// AI step scripts: an AI step record points (+8) at a script of 8-byte entries and keeps a cursor (+12, signed
// byte; -2 means "finished"). Entry byte 0 is a cue code (0 ends the script), the word at +4 a value. These functions
// pick a script, advance the cursor on cues and read the current entry.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepPhase = 0x00;      // byte: phase, also the index of the step's slot record
constexpr uint32_t kStepScript = 8;        // word: script address
constexpr uint32_t kStepCursor = 12;       // signed byte: entry index, kFinished when done
constexpr int8_t kFinished = -2;
constexpr uint32_t kEntrySize = 8;
constexpr uint32_t kEntryValue = 4;        // word of a script entry

// Action selector record (step_action_select): a different record that names a player and an AI step.
constexpr uint32_t kSelectorPlayer = 0x00;      // word: player record
constexpr uint32_t kSelectorStep = 12;          // signed byte: index of its AI step in the context's step table
constexpr uint32_t kSelectorHeadingOut = 52;    // word: set to 32767 by some cue selections
constexpr uint32_t kSelectorCueArmed = 101;     // byte: 1 when the selection came from an armed cue, else 0

// Player record.
constexpr uint32_t kPlayerSlot = 14;          // signed byte: slot index into the context's slot records
constexpr uint32_t kPlayerTeam = 0xD00;       // word: team record
constexpr uint32_t kPlayerEntityIndex = 68;   // s16: index into the context's entity table
constexpr uint32_t kPlayerReach = 1184;       // float, compared with the entity's +116 float
constexpr uint32_t kTeamCategoryKey = 628;    // sub-record of the team record; its word is an entity pointer

// Entity record.
constexpr uint32_t kEntityType = 16;      // byte: type code (switch below)
constexpr uint32_t kEntityReach = 116;    // float
constexpr uint32_t kEntityCue = 19;       // byte: compared with the cue codes 2..4

// Slot record (context +76 / +100 tables).
constexpr uint32_t kSlotCueA = 192;     // signed bytes: the step is finished when they differ
constexpr uint32_t kSlotCueB = 193;
constexpr uint32_t kSlotEnabled = 120;  // word: scripts are only picked when non-zero

// Context (r14) and its records.
constexpr uint32_t kContextWorld = 4;        // word: world record
constexpr uint32_t kContextMatch = 24;       // word: match record
constexpr uint32_t kContextClock = 52;       // word: record whose word at +32 is a frame count
constexpr uint32_t kContextEntities = 56;    // word: entity pointer table
constexpr uint32_t kContextSlots = 76;       // words: slot records by phase / slot byte
constexpr uint32_t kContextSteps = 100;      // words: AI step records by cursor-owner index
constexpr uint32_t kContextPlayers = 196;    // words: player records
constexpr uint32_t kWorldCueActive = 14532;  // signed byte of the world record
constexpr uint32_t kWorldMode = 0;           // signed byte of the world record: 2 disables cues
constexpr uint32_t kWorldCueOwner = 14504;   // word of the world record: low byte is a player index or -2
constexpr uint32_t kMatchDirection = 32;     // float of the match record: its sign picks a script
constexpr uint32_t kMatchHalfTime = 60;      // u16 of the match record: subtracted from some first entries
constexpr uint32_t kMatchSideMode = 72;      // signed byte of the match record
constexpr uint32_t kMatchCueReady = 96;      // byte of the match record
constexpr uint32_t kClockFrames = 32;

// Scripts chosen by pick_script, by phase (zero or not) and direction (positive or not).
constexpr uint32_t kScriptPhase0Positive = 0x0C12CFD0;
constexpr uint32_t kScriptPhase0Other = 0x0C12CFB8;
constexpr uint32_t kScriptPhaseNPositive = 0x0C12D000;
constexpr uint32_t kScriptPhaseNOther = 0x0C12CFE8;
// Scripts whose first entry value is relative to the match's half-time count.
constexpr uint32_t kRelativeScriptA = 0x0C12D138, kRelativeScriptB = 0x0C12D150;
constexpr uint32_t kRelativeScriptC = 0x0C12D168, kRelativeScriptD = 0x0C12D180;

constexpr uint32_t kAdvanceCursor = 0x0C07F36C;     // ai_advance_step_cursor(step): advance the cursor
constexpr uint32_t kTargetPriority = 0x0C0686F4;    // ai_target_in_window(sub-record, player): non-zero when engaged
constexpr uint32_t kPickScript = 0x0C07F0FC;        // ai_pick_step_script(step)
constexpr uint32_t kPickOtherScript = 0x0C07F5DA;   // (step)
constexpr uint32_t kRefreshSlotTable = 0x0C0E7654;  // player_refresh_slot_table(step, value)

uint32_t current_entry(uint32_t step) {
    const int32_t cursor = load<int8_t>(step + kStepCursor);
    return load<uint32_t>(step + kStepScript) + kEntrySize * cursor;
}

}  // namespace

// ai_pick_step_script: when the step's slot (by its phase byte) is enabled, starts the script for that phase and the
// match's direction (positive direction or not) at entry 0.
void pick_script(uint32_t step, ContextPointer context) {
    const float direction = load<float>(load<uint32_t>(context.address + kContextMatch) + kMatchDirection);
    const uint32_t phaseIndex = load<uint8_t>(step + kStepPhase);
    const uint32_t slot = load<uint32_t>(context.address + kContextSlots + 4 * phaseIndex);
    if (load<uint32_t>(slot + kSlotEnabled) == 0) return;
    uint32_t script;
    if (load<int8_t>(step + kStepPhase) == 0) {
        script = direction > 0.0f ? kScriptPhase0Positive : kScriptPhase0Other;
    } else {
        script = direction > 0.0f ? kScriptPhaseNPositive : kScriptPhaseNOther;
    }
    store<uint32_t>(step + kStepScript, script);
    store<int8_t>(step + kStepCursor, 0);
}

// ai_script_entry_value: value of the current script entry. For the first entry of the four relative scripts the match's
// half-time count is subtracted. Returns the low 16 bits.
int32_t script_entry_value(uint32_t step, ContextPointer context) {
    const int32_t cursor = load<int8_t>(step + kStepCursor);
    uint32_t value = load<uint32_t>(current_entry(step) + kEntryValue);
    if (cursor == 0) {
        const uint32_t script = load<uint32_t>(step + kStepScript);
        const uint32_t matchPointer = context.address + kContextMatch;
        if (script == kRelativeScriptA || script == kRelativeScriptB) {
            value -= load<uint16_t>(load<uint32_t>(matchPointer) + kMatchHalfTime);
        }
        if (script == kRelativeScriptC || script == kRelativeScriptD) {
            value -= load<uint16_t>(load<uint32_t>(matchPointer) + kMatchHalfTime);
        }
    }
    return static_cast<int32_t>(value & 0xFFFF);
}

// ai_step_follow_cues: per-frame cue handling of a step. Finishes the step when the slot's two cue bytes differ; while
// the world's cue is active and owned by the player of the step's phase, advances the cursor on a matching cue
// (code 1 always, codes 2..4 when the team entity's cue byte is 1..3); finally advances it once more when the
// player is engaged and the script has ended.
void step_follow_cues(uint32_t step, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    const int32_t slotIndex = load<int8_t>(player + kPlayerSlot);
    const uint32_t slot = load<uint32_t>(ctx + kContextSlots + 4 * slotIndex);
    if (load<int8_t>(slot + kSlotCueA) != load<int8_t>(slot + kSlotCueB)) {
        store<int8_t>(step + kStepCursor, kFinished);
    }

    {
        GuestFrame frame(12);  // two saved registers and the return address
        const uint32_t world = load<uint32_t>(ctx + kContextWorld);
        if (load<int8_t>(world + kWorldCueActive) != 0 && load<int8_t>(world + kWorldMode) != 2) {
            const uint32_t owner = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldCueOwner);
            const int32_t ownerIndex = static_cast<int8_t>(owner);
            if (ownerIndex != kFinished) {
                const uint32_t ownerRecord = load<uint32_t>(ctx + kContextPlayers + 4 * ownerIndex);
                const int32_t phase = load<uint8_t>(step + kStepPhase);
                if (load<int8_t>(ownerRecord + kPlayerSlot) == phase) {
                    const uint32_t entity =
                        load<uint32_t>(load<uint32_t>(ownerRecord + kPlayerTeam) + kTeamCategoryKey);
                    const uint8_t cue = load<uint8_t>(current_entry(step));
                    if (cue == 1) {
                        call_game<void>(kAdvanceCursor, step, player);
                    } else if (cue == 2) {
                        if (load<uint8_t>(entity + kEntityCue) == 1) call_game<void>(kAdvanceCursor, step, player);
                    } else if (cue == 3) {
                        if (load<uint8_t>(entity + kEntityCue) == 2) call_game<void>(kAdvanceCursor, step, player);
                    } else if (cue == 4) {
                        if (load<uint8_t>(entity + kEntityCue) == 3) call_game<void>(kAdvanceCursor, step, player);
                    }
                }
            }
        }
        const uint32_t team = load<uint32_t>(player + kPlayerTeam);
        if (call_game<int32_t>(kTargetPriority, team + kTeamCategoryKey, player) == 0) return;
    }
    if (load<int8_t>(current_entry(step)) != 0) return;
    tail_call_game<void>(kAdvanceCursor, step);
}

// ai_step_select_refresh: when the step's owning AI step is finished, chooses a refresh value from the type of the entity
// the player follows (frame-count limits 330 / 300, the match's side mode, reach comparisons), may start a new
// script, then refreshes the slot table with that value. Returns 1 when it refreshed, 0 for unknown entity types
// or when the owning step is still running.
int32_t step_action_select(uint32_t selector, ContextPointer context) {
    constexpr int32_t kLongLimit = 330;
    constexpr int32_t kShortLimit = kLongLimit - 30;
    constexpr int32_t kModeCue = 5;
    constexpr int32_t kModeScript = 1;
    constexpr uint32_t kHeadingStraight = 32767;
    const uint32_t ctx = context.address;
    const uint32_t player = load<uint32_t>(selector + kSelectorPlayer);
    const int32_t entityIndex = load<int16_t>(player + kPlayerEntityIndex);
    const uint32_t entity = load<uint32_t>(load<uint32_t>(ctx + kContextEntities) + 4 * entityIndex);
    const uint32_t ownerStep = ctx + kContextSteps + 4 * load<int8_t>(selector + kSelectorStep);
    if (load<int8_t>(load<uint32_t>(ownerStep) + kStepCursor) != kFinished) return 0;

    GuestFrame frame(24);  // five saved registers and the return address
    auto frames = [&] { return load<int32_t>(load<uint32_t>(ctx + kContextClock) + kClockFrames); };
    auto side_mode = [&] {
        return static_cast<int32_t>(load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSideMode));
    };
    auto cue_ready = [&] { return load<uint8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchCueReady) == 1; };
    auto owner_step = [&] { return load<uint32_t>(ctx + kContextSteps + 4 * load<int8_t>(selector + kSelectorStep)); };
    auto refresh = [&](uint8_t armed, int32_t value) {
        store<uint8_t>(selector + kSelectorCueArmed, armed);
        call_game<void>(kRefreshSlotTable, selector, value);
        return 1;
    };

    int32_t value = 0;
    switch (load<uint8_t>(entity + kEntityType)) {
        case 17:
            if (!(frames() > kLongLimit)) value = side_mode();
            break;
        case 11:
            if (!(frames() > kLongLimit)) {
                value = side_mode();
                if (static_cast<uint8_t>(value) == kModeScript) call_game<void>(kPickScript, owner_step());
            }
            break;
        case 9:
            if (!(frames() > kShortLimit)) value = side_mode();
            break;
        case 15:
            if (!(frames() > kShortLimit)) value = kModeCue;
            break;
        case 13:
            if (!(frames() > kShortLimit)) {
                const uint32_t match = load<uint32_t>(ctx + kContextMatch);
                value = load<int8_t>(match + kMatchSideMode);
                if (static_cast<uint8_t>(value) == kModeCue && load<uint8_t>(match + kMatchCueReady) == 1) {
                    store<uint32_t>(selector + kSelectorHeadingOut, kHeadingStraight);
                    return refresh(1, value);
                }
                if (static_cast<uint8_t>(value) == kModeScript) {
                    call_game<void>(kPickOtherScript, owner_step());
                    return refresh(1, value);
                }
            }
            break;
        case 16:
            if (!(load<float>(player + kPlayerReach) > load<float>(entity + kEntityReach))) value = kModeCue;
            break;
        case 14:
            if (!(load<float>(player + kPlayerReach) > load<float>(entity + kEntityReach))) value = kModeCue;
            if (static_cast<uint8_t>(value) == kModeCue && cue_ready()) {
                store<uint32_t>(selector + kSelectorHeadingOut, kHeadingStraight);
                return refresh(1, value);
            }
            break;
        case 18:
        case 12:
        case 10: break;
        default: return 0;
    }
    return refresh(0, value);
}

// ai_step_apply_entry: one frame of a player's step script. After the cue handling, unless the step has finished, the
// current entry's byte 1 selects a refresh of the player's slot table (1 -> 1, 2 -> 3, 3 -> 5; any other code does
// nothing and returns 0). Then the entry's value, a heading, is snapped to the nearest eighth of a turn and stored
// in the player's AI record (the selector of step_action_select), the selection is marked armed, and 1 is returned.
int32_t step_apply_entry(uint32_t step, uint32_t player) {
    constexpr uint32_t kFollowCues = 0x0C07F274;   // ai_step_follow_cues(step, player)
    constexpr uint32_t kEntryValue = 0x0C07F65C;   // ai_script_entry_value(step)
    constexpr uint32_t kEntryCode = 1;             // byte of a script entry
    constexpr uint32_t kEighthMask = 0xE000;
    constexpr uint32_t kHalfEighthShift = 12;  // half an eighth of a turn: 1 << 12
    GuestFrame frame(28);  // four saved registers, return address and a copy of the current entry
    const uint32_t selector = load<uint32_t>(player + kPlayerTeam);
    call_game<void>(kFollowCues, step, player);
    if (load<int8_t>(step + kStepCursor) == kFinished) return 0;
    copy_struct_words(frame[0], current_entry(step), kEntrySize);
    const int32_t heading = call_game<int32_t>(kEntryValue, step);
    int32_t stage = 0;
    switch (load<uint8_t>(frame[kEntryCode])) {
        case 1: stage = 1; break;
        case 2: stage = 3; break;
        case 3: stage = 5; break;
        default: return 0;
    }
    call_game<void>(kRefreshSlotTable, selector, stage);
    // Half an eighth (minus half for negative values) is added, then only bits 13..15 are kept.
    const uint32_t half = static_cast<uint32_t>(heading >= 0 ? 1 : -1) << kHalfEighthShift;
    store<uint32_t>(selector + kSelectorHeadingOut, ((half + static_cast<uint32_t>(heading)) & kEighthMask) & 0xFFFF);
    store<uint8_t>(selector + kSelectorCueArmed, 1);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07F052, ai_step_apply_entry, game::player::step_apply_entry)
VS2_GAME_FUNCTION(0x0C07EC8C, ai_step_select_refresh, game::player::step_action_select)
VS2_GAME_FUNCTION(0x0C07F0FC, ai_pick_step_script, game::player::pick_script)
VS2_GAME_FUNCTION(0x0C07F274, ai_step_follow_cues, game::player::step_follow_cues)
VS2_GAME_FUNCTION(0x0C07F65C, ai_script_entry_value, game::player::script_entry_value)
