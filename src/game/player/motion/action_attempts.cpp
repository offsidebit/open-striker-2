// Player AI action attempts: small routines of the per-player dispatcher (ai_player_attempt_dispatcher) that each check whether
// one kind of action applies and, if so, run the game's action pipeline for it:
//
//   1. snd_dispatch_kind(player, other, player's +0 word, mode, kind): picks a
//      handler from the kind and returns a record whose u16 at +4 is a time;
//   2. ai_pipeline_resolve_action_word(player, other, action, that record, the choice pair):
//      fills the 2-byte action word at `action`;
//   3. ai_pipeline_apply_action(player, other, that record, action, four words): applies the action; its result
//      byte (0, 1 or more) is tested by some callers.
//
// `player` (r4) and `other` (r5) are the two records the dispatcher hands to every check; `other` holds the team
// pointer at +0xD00. The match context (r14) holds the object table at +56. What the kinds and modes mean has not
// been established; constants are named by role only.
#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"
#include "player/ai/functions.h"
#include "player/events/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"

namespace vs2::game::player {
namespace {

// A sign-extended byte as a word argument.
uint32_t byte_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }


// Fields of `player`.
constexpr uint32_t kDescriptor = 4;  // word: record whose byte +17 is a type code
constexpr uint32_t kState = 138;  // byte
constexpr uint32_t kObjectIndex = 140;  // u16 into the context's object table
constexpr uint32_t kControlled = 208;  // byte: 1 for the case these checks handle specially
constexpr uint32_t kRoleId = 210;  // u16
constexpr uint32_t kRoleRate = 216;  // float
constexpr uint32_t kRoleFlag = 41;  // byte, set to 1 when a role-6 action was applied

// Fields of `other`.
constexpr uint32_t kOtherFlags = 24;  // word: bit 8 enables the repeat test, bit 1 is compared with the action
constexpr uint32_t kOtherActionIndex = 68;  // s16: object index of the action in progress
constexpr uint32_t kOtherTime = 1180;  // float: time of the action in progress
constexpr uint32_t kTeam = 0xD00;  // word: the team record

// Fields of the team record.
constexpr uint32_t kTeamCell = 204;  // word: map cell passed to player_zone_value_rel
constexpr uint32_t kTeamState = 24;  // byte: 4 selects the code-4 attempt, non-zero bars role 6
constexpr uint32_t kTeamTimer = 96;  // word
constexpr uint32_t kTeamTimerReset = 132;  // word copied into the timer
constexpr uint32_t kTeamStateFlag = 103;  // byte
constexpr uint32_t kTeamApplyByte = 64;  // s8 passed to the apply step

constexpr uint32_t kContextObjects = 56;  // word: table of object pointers
constexpr uint32_t kObjectType = 17;  // byte in an object and in a descriptor

constexpr uint32_t kTimingTable = 0x0C1A092C;  // word per role id: record whose first u16 is a frame count

uint8_t descriptor_type(uint32_t player) { return load<uint8_t>(load<uint32_t>(player + kDescriptor) + kObjectType); }

uint32_t context_object(ContextPointer context, uint32_t index) {
    return load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * index);
}

uint32_t s16_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

// The common tail of the attempts that serve role 6: with a positive rate, the team timer becomes the role's frame
// count divided by the rate (passed through player_predicted_ball_heading); the player's byte +41 is then set. The role and the
// rate are read again each time, as the original does.
void finish_role_action(uint32_t player, uint32_t team) {
    constexpr uint16_t kRole = 6;
    if (load<uint16_t>(player + kRoleId) != kRole) return;
    if (load<float>(player + kRoleRate) > 0.0f) {
        const uint32_t entry = load<uint32_t>(kTimingTable + 4 * load<uint16_t>(player + kRoleId));
        const float frames = static_cast<float>(static_cast<int32_t>(load<uint16_t>(entry)));
        const uint32_t count = op_ftrc(frames / load<float>(player + kRoleRate));
        store<uint32_t>(team + kTeamTimer, call::player_predicted_ball_heading(team, count));
    }
    store<uint8_t>(player + kRoleFlag, 1);
}

}  // namespace

// ai_attempt_type24_action: in state 1 (and, for a controlled player, only with descriptor type 1, or type 26 when the object
// it points at is of type 23), prepares an action; when the preparation leaves its byte clear, runs the pipeline in
// mode 2 and applies the action if it resolved to an object of type 24. Returns 1 when applied.
int32_t attempt_type24_action(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint8_t kRequiredState = 1, kControlledValue = 1;
    constexpr uint8_t kTypeLinked = 26, kLinkedObjectType = 23, kTypePlain = 1, kResolvedType = 24;
    constexpr uint32_t kMode = 2;

    if (load<uint8_t>(player + kState) != kRequiredState) return 0;
    if (load<uint8_t>(player + kControlled) == kControlledValue) {
        if (descriptor_type(player) == kTypeLinked) {
            if (load<uint8_t>(context_object(context, load<uint16_t>(player + kObjectIndex)) + kObjectType) !=
                kLinkedObjectType)
                return 0;
        } else if (descriptor_type(player) != kTypePlain) {
            return 0;
        }
    }

    uint8_t kind = 0;
    ActionChoice choice;
    ActionWord action;
    call::ai_pipeline_prepare_action(player, other, choice, 0u);
    if (choice.zone != 0) return 0;

    const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), kMode, kind);
    const uint32_t cell = load<uint32_t>(load<uint32_t>(other + kTeam) + kTeamCell);
    choice.zone = static_cast<int8_t>(call::player_zone_value_rel(other, cell));
    choice.half = 0;
    call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
    if (load<uint8_t>(context_object(context, action.index()) + kObjectType) != kResolvedType) return 0;
    call::ai_pipeline_apply_action(player, other, record, action, widen_byte(choice.zone),
                                   widen_byte(choice.half), 12u, 1u);
    return 1;
}

// ai_attempt_pass_action: runs the pipeline in mode 0 with kind 8, the pass flag (state 80) or the passing-lane check
// deciding its pointer byte; applies the result unless `other` has repeat testing on (bit 8) and the action is the
// one already in progress with the same side bit. Always returns 1.
int32_t attempt_pass_action(uint32_t player, uint32_t other) {
    constexpr uint8_t kKindValue = 8;
    constexpr uint8_t kPassState = 80;
    constexpr uint32_t kMode = 0;
    constexpr uint32_t kRepeatBit = 8, kSideBit = 1;

    uint8_t kind = kKindValue;
    ActionChoice choice;
    ActionWord action;
    const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), kMode, kind);
    if (load<uint8_t>(player + kState) == kPassState)
        call::ai_pick_pass_code(player, other, choice);
    else
        call::ai_zone_cell_pair(player, other, choice);
    call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
    const uint32_t flags = load<uint32_t>(other + kOtherFlags);
    if (((flags >> kRepeatBit) & 1) != 0 && action.index() == s16_word(other + kOtherActionIndex) &&
        action.side() == ((flags >> kSideBit) & 1))
        return 1;
    call::ai_pipeline_apply_action(player, other, record, action, widen_byte(choice.zone),
                                   widen_byte(choice.half), 0u, 0u);
    return 1;
}

// ai_attempt_mark_action: for a controlled player in state 7 or 9 whose role is 6 (with the team not busy) or who points at
// an object of type 3: clears the pass state, restarts the team timer, runs the pipeline in mode 1 and applies the
// action - unless it is the action in progress (same index and, without repeat testing, the same time). When the
// apply step's result byte is 0 or 1 and the role is 6, marks the player and, with a positive rate, sets the team
// timer to the role's frame count divided by the rate. Returns 1 when applied, else 0.
int32_t attempt_mark_action(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint8_t kStateA = 7, kStateB = 9, kControlledValue = 1;
    constexpr uint16_t kMarkingRole = 6;
    constexpr uint8_t kMarkingObjectType = 3;
    constexpr uint32_t kMode = 1;
    constexpr uint32_t kRepeatBit = 8;
    constexpr uint8_t kMaxAppliedResult = 1;

    const uint32_t team = load<uint32_t>(other + kTeam);
    const uint8_t state = load<uint8_t>(player + kState);
    if (state != kStateA && state != kStateB) return 0;
    if (load<uint8_t>(player + kControlled) != kControlledValue) return 0;
    if (load<int8_t>(team + kTeamState) != 0 || load<uint16_t>(player + kRoleId) != kMarkingRole) {
        if (load<uint8_t>(context_object(context, load<uint16_t>(player + kRoleId)) + kObjectType) !=
            kMarkingObjectType)
            return 0;
    }

    uint8_t kind = 0;
    ActionChoice choice;
    ActionWord action;
    call::ai_reset_on_state_entry(player, other, 0u);
    store<uint32_t>(team + kTeamTimer, load<uint32_t>(team + kTeamTimerReset));
    call::ai_update_pose(team, 1u);
    store<uint8_t>(team + kTeamStateFlag, 1);
    call::ai_pipeline_prepare_action(player, other, choice, 0u);
    const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), kMode, kind);
    call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
    if (action.index() == s16_word(other + kOtherActionIndex)) {
        if (((load<uint32_t>(other + kOtherFlags) >> kRepeatBit) & 1) != 0) return 0;
        const float time = static_cast<float>(static_cast<int32_t>(load<uint16_t>(record + 4)));
        if (!(time == load<float>(other + kOtherTime))) return 0;
    }
    const uint8_t applied = static_cast<uint8_t>(
        call::ai_pipeline_apply_action(player, other, record, action, byte_word(team + kTeamApplyByte),
                                       widen_byte(choice.half), 0u, 1u));
    if (static_cast<int32_t>(applied) > kMaxAppliedResult) return 0;
    finish_role_action(player, team);
    return 1;
}

// ai_attempt_support_actions: for an uncontrolled player whose `other` passes player_test_flags_0x18 (and, with repeat testing on,
// whose +68 word is not -1): while the player's +117 count is above 1, up to four times, runs the pipeline in mode 1
// and applies the action - pushing 1 as the first flag unless the resolved object's byte +24 is 2. Each pass first
// turns the player's code byte +199 into 2 when the saved code was 20, 21 or 89, and takes the zone value of the
// player's cell when the context's +8 record matches `other` and the +68 word is 42 (else prepares the action).
// Finishes like the other role-6 attempts and returns 1; returns 0 when a check fails.
int32_t attempt_support_actions(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr int32_t kFlagsPass = 1;
    constexpr uint32_t kRepeatBit = 8;
    constexpr uint32_t kLinkWord = 68;  // word of `player`: -1 (none), 42 (zone case)
    constexpr int32_t kNoLink = -1, kZoneLink = 42;
    constexpr uint32_t kCode = 199;  // byte of `player`
    constexpr uint8_t kCodeA = 21, kCodeB = 20, kCodeC = 89, kCodeReplacement = 2;
    constexpr uint32_t kCell = 52;  // word of `player`
    constexpr uint32_t kCount = 117;  // byte of `player`: the loop runs while it is above 1
    constexpr uint32_t kResolvedFlag = 197;  // byte of `player`, cleared after each resolution
    constexpr uint32_t kContextSide = 8;  // word: record whose +60 word is compared with `other`'s +12 byte
    constexpr uint32_t kSideWord = 60, kOtherSide = 12;
    constexpr uint32_t kObjectFlag = 24;  // byte of the resolved object
    constexpr uint8_t kNoFlagValue = 2;
    constexpr int32_t kMaxPasses = 5;  // the pass counter starts at 1
    constexpr uint32_t kMode = 1;

    int32_t pass = 1;
    uint8_t kind = 0;
    ActionChoice choice;
    ActionWord action;
    const uint32_t team = load<uint32_t>(other + kTeam);
    if (static_cast<int32_t>(call::player_test_flags_0x18(other)) != kFlagsPass) return 0;
    if (load<int8_t>(player + kControlled) != 0) return 0;
    if (((load<uint32_t>(other + kOtherFlags) >> kRepeatBit) & 1) != 0 && load<int32_t>(player + kLinkWord) == kNoLink)
        return 0;

    const uint8_t code = load<uint8_t>(player + kCode);
    while (load<uint8_t>(player + kCount) > 1) {
        if (code == kCodeA || code == kCodeB || code == kCodeC) store<uint8_t>(player + kCode, kCodeReplacement);
        const uint32_t side = load<uint32_t>(load<uint32_t>(context.address + kContextSide) + kSideWord);
        if (side == byte_word(other + kOtherSide) && load<int32_t>(player + kLinkWord) == kZoneLink) {
            choice.zone = static_cast<int8_t>(call::player_zone_value_rel(other, load<uint32_t>(player + kCell)));
            choice.half = 0;
        } else {
            call::ai_pipeline_prepare_action(player, other, choice, 0u);
        }
        const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), kMode, kind);
        call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
        store<uint8_t>(player + kResolvedFlag, 0);
        const uint32_t object = context_object(context, action.index());
        const uint32_t check = widen_byte(choice.half);
        const uint32_t firstFlag = load<uint8_t>(object + kObjectFlag) == kNoFlagValue ? 0u : 1u;
        call::ai_pipeline_apply_action(player, other, record, action, byte_word(team + kTeamApplyByte), check,
                                       0u, firstFlag);
        if (++pass >= kMaxPasses) break;
    }
    finish_role_action(player, team);
    return 1;
}

// ai_apply_phase2_preset_action: in match phase 2, `other`'s action id (s16 +68) selects a preset action. Ids 469, 470 and 473 copy
// the preset word at 0C12BAD2 and pick its mode at random: mode 1 when rand * (options +44) / 6 truncates to 1,
// otherwise mode 20..29 when the +20 record's byte +126 is -2, else mode 30. Id 472 (with the options' byte +9
// equal to `other`'s byte +14 and the per-slot byte at options +324 equal to 7) copies 0C12BAD4, takes its mode
// from the slot's byte at options +341 and clears the +324 byte. Either way the action is applied with the preset
// record at 0C12BE14; returns the apply step's result byte (0 when nothing was applied).
uint32_t apply_preset_action(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint32_t kPresetRecord = 0x0C12BE14;
    constexpr uint32_t kPresetWordRandom = 0x0C12BAD2, kPresetWordSlot = 0x0C12BAD4;
    constexpr uint32_t kContextMatch = 52, kMatchPhase = 16;  // s16 phase of the match record
    constexpr int16_t kPlayPhase = 2;
    constexpr uint32_t kContextOptions = 24, kContextSideRecord = 20;
    constexpr uint32_t kOptionsScale = 44;  // float
    constexpr uint32_t kOptionsSide = 9;  // byte compared with `other`'s byte +14
    constexpr uint32_t kOptionsSlotCode = 324, kOptionsSlotMode = 341;  // per-slot bytes, indexed by `other`'s +13
    constexpr uint32_t kSideRecordCode = 126;  // s8; -2 selects the random 20..29 mode
    constexpr uint32_t kOtherSide = 14, kOtherSlot = 13;
    constexpr uint16_t kIdRandomA = 469, kIdRandomB = 470, kIdRandomC = 473, kIdSlot = 472;
    constexpr uint8_t kSlotReady = 7;
    constexpr int8_t kRandomModeCode = -2;
    constexpr float kScaleDivisor = 6.0f, kModeSpread = 10.0f;
    constexpr uint32_t kModeBase = 20;
    constexpr uint32_t kModeOne = 1, kModeThirty = 30;

    const uint32_t id = load<uint16_t>(other + kOtherActionIndex);
    auto match_phase = [&] { return load<int16_t>(load<uint32_t>(context.address + kContextMatch) + kMatchPhase); };
    auto options = [&] { return load<uint32_t>(context.address + kContextOptions); };
    if (match_phase() != kPlayPhase) return 0;
    if (id == kIdRandomA || id == kIdRandomB || id == kIdRandomC) {
        ActionWord action = action_word_at(kPresetWordRandom);
        const float random = call::rand_float_abs();  // the options pointer is read after the call
        const float scaled = random * load<float>(options() + kOptionsScale);
        if (op_ftrc(scaled / kScaleDivisor) == 1) {
            action.set_mode(kModeOne);
        } else if (load<int8_t>(load<uint32_t>(context.address + kContextSideRecord) + kSideRecordCode) ==
                   kRandomModeCode) {
            const uint32_t spread = op_ftrc(call::rand_float_abs() * kModeSpread);
            action.set_mode(static_cast<uint8_t>(spread) + kModeBase);
        } else {
            action.set_mode(kModeThirty);
        }
        return static_cast<uint8_t>(call::ai_pipeline_apply_action(player, other,
                                                                   kPresetRecord, action,
                                                                   1u, 0u, 0u, 1u));
    }
    if (match_phase() != kPlayPhase) return 0;
    if (id != kIdSlot) return 0;
    if (static_cast<uint32_t>(load<uint8_t>(options() + kOptionsSide)) != byte_word(other + kOtherSide)) return 0;
    if (load<uint8_t>(options() + kOptionsSlotCode + byte_word(other + kOtherSlot)) != kSlotReady) return 0;
    ActionWord action = action_word_at(kPresetWordSlot);
    action.set_mode(load<uint8_t>(options() + kOptionsSlotMode + byte_word(other + kOtherSlot)));
    store<uint8_t>(options() + kOptionsSlotCode + byte_word(other + kOtherSlot), 0);
    return static_cast<uint8_t>(call::ai_pipeline_apply_action(player, other, kPresetRecord,
                                                               action, 1u, 0u, 0u, 1u));
}

// ai_attempt_code4_action: when the team's byte +24 is 4, sets the player's code +197 to 4 (its old value becomes the kind)
// and, for a player whose byte +137 is 1 and whose situation code (ai_situation_code) is non-zero, sets the code +199 to
// 89 and runs the pipeline in mode 0 (preparing with flag 1); returns 1 when the action resolved to object 520 or 521
// and the apply step returned 1. With the team byte not 4, a code +197 of 4 is cleared. Returns 0 otherwise.
int32_t attempt_code4_action(uint32_t player, uint32_t other) {
    constexpr uint32_t kCode = 197, kNextCode = 199, kReady = 137;  // bytes of `player`
    constexpr uint8_t kTeamMode = 4, kCodeValue = 4, kNextCodeValue = 89, kReadyValue = 1;
    constexpr uint32_t kTargetA = 520, kTargetB = 521;
    constexpr uint8_t kAppliedValue = 1;
    constexpr uint32_t kMode = 0;

    uint8_t kind = load<uint8_t>(player + kCode);
    ActionChoice choice;
    ActionWord action;
    const uint32_t team = load<uint32_t>(other + kTeam);
    if (load<uint8_t>(team + kTeamState) != kTeamMode) {
        if (load<uint8_t>(player + kCode) == kCodeValue) store<uint8_t>(player + kCode, 0);
        return 0;
    }
    store<uint8_t>(player + kCode, kCodeValue);
    const uint8_t situation = static_cast<uint8_t>(call::ai_situation_code(player, other));
    if (load<uint8_t>(player + kReady) != kReadyValue) return 0;
    if (situation == 0) return 0;
    store<uint8_t>(player + kNextCode, kNextCodeValue);
    const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), kMode, kind);
    call::ai_pipeline_prepare_action(player, other, choice, 1u);
    call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
    const uint32_t target = action.index();
    if (target != kTargetA && target != kTargetB) return 0;
    return static_cast<uint8_t>(call::ai_pipeline_apply_action(player, other, record, action,
                                                               widen_byte(choice.zone), widen_byte(choice.half),
                                                               1u, 1u)) == kAppliedValue ? 1 : 0;
}

// ai_perform_requested_action: for a player with the request byte +40 set, chooses the record for its code +199 - an animation key
// (codes 49..51, 82..85, 92, 96, 101, 125), a target object (codes 18, 19, 81, 93..95, 97..100), the preset record
// with a preset word whose mode comes from the selected player's float +1184 (code 90), or the kind dispatch (any
// other code) - resolves the action (except for code 90) and applies it. When applied (result byte 1) it clears the
// context's +16 controller record if that one belongs to `other`'s side, stores `other`'s +1184 rate through
// player_set_value_4a4_clear_flag_100, sets byte +42, stores the 16-bit difference of the player's +12 and `other`'s +44 words at +20, clears
// the bytes +40/+41 and returns 1; otherwise it restores the code +199, clears +40 and returns 0.
int32_t perform_requested_action(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint32_t kPresetRecord = 0x0C12BE14;
    constexpr uint32_t kPresetWordSide = 0x0C12BAE0, kPresetWordPlain = 0x0C12BADE;
    constexpr uint32_t kCode = 197, kNextCode = 199;  // bytes of `player`
    constexpr uint32_t kRequest = 40, kDone = 41, kStarted = 42;
    constexpr uint32_t kPosition = 12, kOffset = 20;  // words of `player`
    constexpr uint32_t kOtherPosition = 44, kOtherSide = 12, kRate = 1184;
    constexpr uint32_t kContextSelection = 8, kSelectionIndex = 188;  // record holding a player index
    constexpr uint32_t kContextPlayers = 196;  // inline table of player records
    constexpr uint32_t kContextController = 16, kControllerSide = 16;
    constexpr uint32_t kSelectedFlags = 24, kSelectedSideBit = 1;
    constexpr uint32_t kModeBias = 2;
    constexpr uint8_t kAppliedValue = 1;

    uint8_t kind = load<uint8_t>(player + kCode);
    const int8_t savedCode = load<int8_t>(player + kNextCode);
    ActionChoice choice;
    ActionWord action;
    if (load<int8_t>(player + kRequest) == 0) return 0;

    uint32_t record;
    bool resolve = true;
    switch (load<uint8_t>(player + kNextCode)) {
        case 49:
        case 50:
        case 51:
        case 82:
        case 83:
        case 101:
        case 84:
        case 85:
        case 125:
        case 92:
        case 96:
            call::ai_cell_value_for_difference(player, other, choice);
            record = call::player_anim_key_for_action(player);
            break;
        case 18:
        case 19:
        case 81:
        case 93:
        case 94:
        case 95:
        case 97:
        case 98:
        case 99:
        case 100:
            call::ai_cell_value_for_difference(player, other, choice);
            record = call::player_select_target_obj(player, other, load<uint32_t>(player));
            break;
        case 90: {
            const uint32_t index =
                load<uint32_t>(load<uint32_t>(context.address + kContextSelection) + kSelectionIndex);
            const uint32_t selected = load<uint32_t>(context.address + kContextPlayers + 4 * index);
            record = kPresetRecord;
            const bool side = ((load<uint32_t>(selected + kSelectedFlags) >> kSelectedSideBit) & 1) != 0;
            action = action_word_at(side ? kPresetWordSide : kPresetWordPlain);
            action.set_mode(op_ftrc(load<float>(selected + kRate)) + kModeBias);
            choice = {1, 0};
            resolve = false;
            break;
        }
        default: {
            call::player_lookup_map_cell_value(player, other, choice);
            record = call::anim_key_dispatch(player, other, load<uint32_t>(player), 0u, kind);
            break;
        }
    }
    if (resolve) call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
    const uint8_t applied = static_cast<uint8_t>(
        call::ai_pipeline_apply_action(player, other, record, action, widen_byte(choice.zone),
                                       widen_byte(choice.half), 0u, 1u));
    if (applied != kAppliedValue) {
        store<int8_t>(player + kNextCode, savedCode);
        store<uint8_t>(player + kRequest, 0);
        return 0;
    }
    const uint32_t controller = load<uint32_t>(context.address + kContextController);
    if (load<uint32_t>(controller + kControllerSide) == byte_word(other + kOtherSide))
        call::player_clear_state_flags(load<uint32_t>(context.address + kContextController));
    call::player_set_value_4a4_clear_flag_100(other, load<float>(other + kRate));
    store<uint8_t>(player + kStarted, 1);
    const uint32_t offset = load<uint32_t>(player + kPosition) - load<uint32_t>(other + kOtherPosition);
    store<int32_t>(player + kOffset, static_cast<int16_t>(offset));
    store<uint8_t>(player + kRequest, 0);
    store<uint8_t>(player + kDone, 0);
    return 1;
}

// ai_apply_paired_presets: paired preset actions. Skipped (returning 1) for a controlled player. Otherwise, with the player's
// code +197 cleared for the duration when its state is 1, `other`'s action id (s16 +68) selects:
//  * ids 0..2: when `other` is its team's current player (team table entry +776 equals its byte +12) and the
//    partner named by the team of `other`'s byte +15 qualifies (match flag at +14680 of the context's +4 record, the
//    partner team's byte +556, both teams' +168 counts below 5, both players in a special state, x distance below
//    5461), applies two preset words - picked by the team flags +180 and ordered by the teams' +148 floats - one to
//    `player` with `other`, the other to the partner team's +628 record with the partner;
//  * ids 392..395: unless the match flag is set, applies the preset word at 0C12BAA4 to `player` with `other`.
// Returns 1 when something was applied (0 otherwise), after restoring the code +197.
int32_t apply_paired_presets(uint32_t player, uint32_t other, ContextPointer context) {
    constexpr uint32_t kPresetRecord = 0x0C12BE14;
    constexpr uint32_t kPresetFlaggedA = 0x0C12BAAA, kPresetFlaggedB = 0x0C12BAAC;
    constexpr uint32_t kPresetPlainA = 0x0C12BAAE, kPresetPlainB = 0x0C12BAB0;
    constexpr uint32_t kPresetSingle = 0x0C12BAA4;
    constexpr uint32_t kCode = 197;
    constexpr uint8_t kControlledValue = 1, kStateValue = 1;
    constexpr uint32_t kContextMatchFlags = 4, kMatchFlag = 14680;  // s8 in the context's +4 record
    constexpr uint32_t kContextTeams = 76, kContextPlayers = 196;
    constexpr uint32_t kTeamCurrent = 776;  // word: index of the team's current player
    constexpr uint32_t kOtherSide = 12, kOtherTeam = 14, kOtherPartnerTeam = 15, kOtherX = 44;
    constexpr uint32_t kTeamReady = 556, kTeamCount = 168, kTeamFlags = 180, kTeamWeight = 148;
    constexpr uint32_t kTeamPartnerRecord = 628;
    constexpr uint32_t kFlaggedMask = 0xC;
    constexpr uint8_t kMaxCount = 5;
    constexpr uint32_t kMaxDistance = 5461;
    constexpr int16_t kIdPairFirst = 0, kIdPairSecond = 2, kIdPairThird = 1;
    constexpr int16_t kIdSingleFirst = 392, kIdSingleLast = 395;

    int32_t result = 0;
    if (load<uint8_t>(player + kControlled) == kControlledValue) return 1;
    const int8_t savedCode = load<int8_t>(player + kCode);
    if (load<uint8_t>(player + kState) == kStateValue && savedCode != 0)
        store<uint8_t>(player + kCode, 0);

    auto team_of_byte = [&](uint32_t offset) {
        return load<uint32_t>(context.address + kContextTeams + 4 * byte_word(other + offset));
    };
    auto match_flag = [&] { return load<int8_t>(load<uint32_t>(context.address + kContextMatchFlags) + kMatchFlag); };
    const int16_t id = load<int16_t>(other + kOtherActionIndex);
    if (id == kIdPairFirst || id == kIdPairSecond || id == kIdPairThird) {
        if (load<uint32_t>(team_of_byte(kOtherTeam) + kTeamCurrent) != byte_word(other + kOtherSide)) goto done;
        const uint32_t team = load<uint32_t>(other + kTeam);
        const uint32_t partnerIndex = load<uint32_t>(team_of_byte(kOtherPartnerTeam) + kTeamCurrent);
        const uint32_t partner = load<uint32_t>(context.address + kContextPlayers + 4 * partnerIndex);
        const uint32_t partnerTeam = load<uint32_t>(partner + kTeam);
        if (match_flag() != 1) goto done;
        if (load<int8_t>(partnerTeam + kTeamReady) != 1) goto done;
        if (load<uint8_t>(team + kTeamCount) >= kMaxCount) goto done;
        if (load<uint8_t>(partnerTeam + kTeamCount) >= kMaxCount) goto done;
        if (static_cast<int32_t>(call::player_owner_action_is_special(other)) != 1) goto done;
        if (static_cast<int32_t>(call::player_owner_action_is_special(partner)) != 1) goto done;
        // The x distance, re-read for each use as the original does.
        auto dx = [&] {
            return static_cast<int32_t>(
                static_cast<int16_t>(load<uint32_t>(partner + kOtherX) - load<uint32_t>(other + kOtherX)));
        };
        const uint32_t distance = static_cast<uint32_t>(dx() >= 0 ? dx() : -dx());
        if ((distance & 0xFFFF) >= kMaxDistance) goto done;
        const bool flagged = (load<uint32_t>(team + kTeamFlags) & kFlaggedMask) != 0;
        const uint32_t presetA = flagged ? kPresetFlaggedA : kPresetPlainA;
        const uint32_t presetB = flagged ? kPresetFlaggedB : kPresetPlainB;
        const bool heavier =
            load<float>(team + kTeamWeight) > load<float>(partnerTeam + kTeamWeight);
        ActionWord playerAction = action_word_at(heavier ? presetB : presetA);
        ActionWord partnerAction = action_word_at(heavier ? presetA : presetB);
        call::ai_pipeline_apply_action(player, other, kPresetRecord, playerAction, 1u, 0u,
                                       0u, 1u);
        call::ai_pipeline_apply_action(partnerTeam + kTeamPartnerRecord, partner,
                                       kPresetRecord, partnerAction, 1u, 0u, 0u, 1u);
        result = 1;
    } else if (id >= kIdSingleFirst && id <= kIdSingleLast) {
        if (match_flag() != 0) goto done;
        ActionWord action = action_word_at(kPresetSingle);
        call::ai_pipeline_apply_action(player, other, kPresetRecord, action, 1u, 0u, 0u,
                                       1u);
        result = 1;
    }
done:
    store<int8_t>(player + kCode, savedCode);
    return result;
}

// ai_attempt_general_action: the general action attempt for mode `mode`. Gives up (returning 0 at once) for a controlled player
// with descriptor byte +19 set, without the team's +208/+556 flags, or when the context's +8 record names `other`'s
// side. Then, unless the state byte excludes it (30 always proceeds; others need a clear +19 byte of the +0 record
// and, besides 26, neither +18 type 7 nor state 23), it takes the zone pair of the team's cell (the second value
// goes to the team's +92 word), tries ai_attempt_phase6_action for a team in phase 6 (gated by a timer below 5/36 or by
// ai_track_side_test, and by the context's side), and otherwise runs the pipeline: an action resolving to an object of
// type 23 (or 9 with the team's +120 word 1) is applied first with flag 6; if that result byte is above 1, or for
// other objects, the action is prepared and resolved again and - unless a controlled player's role id matches it -
// applied when it targets an object of type 26 (with `other`'s bit 10 set or a state other than 26).
// Returns 1 when an action was taken or a mode-0 team flag says so, after restoring the player's +199 code, +68
// word and +117 count (to 3).
int32_t attempt_general_action(uint32_t player, uint32_t other, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kNextCode = 199, kLink = 68, kCount = 117;  // restored on the way out
    constexpr uint8_t kRestoredCount = 3;
    constexpr uint32_t kRecordFlags = 19, kRecordType = 18;  // bytes of the descriptor and +0 records
    constexpr uint32_t kDescriptorClass = 24;  // byte of the descriptor
    constexpr uint8_t kStateAlways = 30, kStateLoose = 26, kStateExcluded = 23, kRecordTypeExcluded = 7;
    constexpr uint8_t kDescriptorClassDone = 2;
    constexpr uint32_t kTeamEnabled = 208, kTeamReady = 556, kTeamPhase = 964, kTeamZoneWord = 92;
    constexpr uint32_t kTeamCurrentFlag = 120;
    constexpr uint8_t kTeamPhaseValue = 6;
    constexpr uint32_t kContextSide = 8, kSideWord = 60, kSideMode = 4, kSideOwner = 192;
    constexpr uint32_t kContextTimers = 4, kTimerRecord = 14488, kTimerValue = 20;
    constexpr float kTimerLimit = 0x1.1c71c6p-3f;  // game value 0.138888881 (0x3E0E38E3), about 5/36
    constexpr uint32_t kContextTeams = 76;
    constexpr uint32_t kOtherSide = 12, kOtherSlot = 13, kOtherTeam = 14;
    constexpr uint32_t kOtherBit10 = 10;
    constexpr uint8_t kTypeFirst = 23, kTypeFirstAlternative = 9, kTypeSecond = 26;
    constexpr uint8_t kMaxAppliedResult = 1;

    const int8_t savedCode = load<int8_t>(player + kNextCode);
    const uint32_t savedLink = load<uint32_t>(player + kLink);
    uint8_t kind = 0;
    ActionChoice choice;
    ActionWord action;
    const uint32_t team = load<uint32_t>(other + kTeam);
    const uint8_t state = load<uint8_t>(player + kState);
    if (load<uint8_t>(player + kControlled) == 1 &&
        load<int8_t>(load<uint32_t>(player + kDescriptor) + kRecordFlags) != 0)
        return 0;
    if (load<int8_t>(team + kTeamEnabled) == 0) return 0;
    if (load<int8_t>(team + kTeamReady) == 0) return 0;
    auto side_record = [&] { return load<uint32_t>(context.address + kContextSide); };
    if (load<uint32_t>(side_record() + kSideWord) == byte_word(other + kOtherSide)) return 0;

    int32_t result = 0;
    auto restore = [&] {
        store<int8_t>(player + kNextCode, savedCode);
        store<uint32_t>(player + kLink, savedLink);
        store<uint8_t>(player + kCount, kRestoredCount);
    };
    if (state != kStateAlways) {
        if (load<int8_t>(load<uint32_t>(player) + kRecordFlags) != 0) {
            restore();
            return result;
        }
        if (state != kStateLoose) {
            if (load<uint8_t>(load<uint32_t>(player) + kRecordType) == kRecordTypeExcluded || state == kStateExcluded) {
                restore();
                return result;
            }
        }
    }

    uint8_t zoneByte = 0;
    uint32_t zoneWord = 0;
    call::player_zone_pair_rel(other, load<uint32_t>(team + kTeamCell), zoneByte, zoneWord);
    store<uint32_t>(team + kTeamZoneWord, zoneWord);
    const int8_t zone = static_cast<int8_t>(zoneByte);
    choice.zone = zone;
    choice.half = 1;
    if (load<uint8_t>(team + kTeamPhase) == kTeamPhaseValue) {
        const uint32_t timers = load<uint32_t>(load<uint32_t>(context.address + kContextTimers) + kTimerRecord);
        const bool early = kTimerLimit > load<float>(timers + kTimerValue);
        if (early || call::ai_track_side_test(player) == 1) {
            const bool ownSide = load<int32_t>(side_record() + kSideMode) == 1 &&
                                 load<uint32_t>(side_record() + kSideOwner) == byte_word(other + kOtherSide);
            if (!ownSide) {
                if (call::ai_attempt_phase6_action(player, other, mode) == 1) {
                    restore();
                    return 1;
                }
                restore();
            }
        }
    }
    if (load<uint8_t>(player + kControlled) == 1 &&
        load<uint8_t>(load<uint32_t>(player + kDescriptor) + kDescriptorClass) == kDescriptorClassDone) {
        restore();
        return 1;
    }

    const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), mode, kind);
    call::ai_pipeline_resolve_action_word(player, other, action, record,
                                          choice);
    const uint32_t object = context_object(context, action.index());
    const uint32_t objectType = load<uint8_t>(object + kObjectType);
    bool applyFirst = objectType == kTypeFirst;
    if (!applyFirst) {
        const uint32_t otherTeam = load<uint32_t>(context.address + kContextTeams + 4 * byte_word(other + kOtherTeam));
        applyFirst =
            load<int32_t>(otherTeam + kTeamCurrentFlag) == 1 && objectType == kTypeFirstAlternative;
    }
    bool retry = true;
    if (applyFirst) {
        const uint8_t applied = static_cast<uint8_t>(
            call::ai_pipeline_apply_action(player, other, record, action,
                                           widen_byte(zone), widen_byte(choice.half), 6u, 1u));
        if (static_cast<int32_t>(applied) <= kMaxAppliedResult) {
            result = 1;
            retry = false;
        }
    }
    if (retry) {
        call::ai_pipeline_prepare_action(player, other, choice, 0u);
        call::ai_pipeline_resolve_action_word(player, other, action, record,
                                              choice);
        if (load<uint8_t>(player + kControlled) == 1 &&
            load<uint16_t>(player + kRoleId) == action.index()) {
            restore();
            return 1;
        }
        const uint32_t target = context_object(context, action.index());
        if (load<uint8_t>(target + kObjectType) == kTypeSecond &&
            (((load<uint32_t>(other + kOtherFlags) >> kOtherBit10) & 1) == 1 ||
             load<uint8_t>(player + kState) != kStateLoose)) {
            const uint8_t applied = static_cast<uint8_t>(
                call::ai_pipeline_apply_action(player, other, record, action,
                                               widen_byte(zone), widen_byte(choice.half), 0u, 1u));
            if (static_cast<int32_t>(applied) <= kMaxAppliedResult) result = 1;
        }
    }
    if (load<int8_t>(team + kTeamReady) == 1 && (mode & 0xFF) == 0 && load<int8_t>(other + kOtherSlot) != 0) result = 1;
    restore();
    return result;
}

// ai_attempt_budgeted_action: the action attempt with a pass budget. After ai_eligibility_test allows it, a code byte is chosen - 7 when
// `other` is its team's current player and ai_action_list_gate accepts, else from the team phase +964 (6: 4 when a match
// timer passed 100/9, otherwise 8 or 1 by the player's byte +49; 3: 9; 4: 10; other phases: 8 or 1) - and the action
// is prepared with it (and, for a controlled player, must pass ai_action_vetoed). Then up to one pass (two when the kind
// - the player's +197 code, or 0 in mode 1 - is 0) runs the pipeline in `mode`; an action on an object whose byte
// +24 is 1 is applied with the code, ending the attempt when the result byte is 0 or 1 (the range check of `other`
// can veto that for a late timer outside `other`'s side). Some states of the player add a pass or, for count 5
// with code 77, end the attempt with 1 at once. Finally the team's +156 byte (for a side without the +13 flag) is
// set when the last object's byte +19 is 2 and the result is 4, else cleared, the player's +199 code, +68 word and
// +117 count (to 3) are restored and the +20 record's word +272 is cleared. Returns 1 when an action was applied.
int32_t attempt_budgeted_action(uint32_t player, uint32_t other, uint8_t mode, ContextPointer context) {
    constexpr uint32_t kCurrentCode = 197, kNextCode = 199, kLink = 68, kCount = 117, kBusy = 127, kAlt = 49;
    constexpr uint8_t kRestoredCount = 3;
    constexpr uint32_t kContextTeams = 76, kContextFlags = 84, kTeamCurrent = 776, kSideFlag = 156;
    constexpr uint32_t kContextController = 20, kControllerWord = 272;
    constexpr uint32_t kContextTimers = 4, kTimerRecord = 14488, kTimerValue = 20, kTimerValue2 = 24;
    constexpr uint32_t kTimerOwner = 14504;
    constexpr float kLateTimer = 0x1.638e36p+3f;  // game value 11.1111097 (0x4131C71B), about 100/9
    constexpr float kRangeTimer = 0x1.bc71c4p+1f;  // game value 3.47222185 (0x405E38E2), about 125/36
    constexpr uint32_t kTeamAltCode = 65, kTeamPhase = 964, kTeamReady = 556;
    constexpr uint32_t kOtherSide = 12, kOtherSlot = 13, kOtherTeam = 14;
    constexpr uint32_t kObjectFlag = 24, kObjectClass = 19;
    constexpr uint8_t kObjectType8 = 8;
    constexpr uint8_t kMaxAppliedResult = 1;

    uint8_t actionCode = 0;
    ActionChoice choice;
    ActionWord action;
    const uint32_t team = load<uint32_t>(other + kTeam);
    int32_t result = 0;
    if (call::ai_eligibility_test(player, other, widen_byte(static_cast<int8_t>(mode))) == 0) return 0;

    auto controller = [&] { return load<uint32_t>(context.address + kContextController); };
    auto timers = [&] { return load<uint32_t>(load<uint32_t>(context.address + kContextTimers) + kTimerRecord); };
    bool decided = false;
    const uint32_t otherTeam = load<uint32_t>(context.address + kContextTeams + 4 * byte_word(other + kOtherTeam));
    if (load<uint32_t>(otherTeam + kTeamCurrent) == byte_word(other + kOtherSide) &&
        call::ai_action_list_gate(controller(), other, choice) == 1) {
        actionCode = 7;
        decided = true;
    }
    if (!decided) {
        const uint8_t altCode = load<uint8_t>(team + kTeamAltCode);
        auto by_alt_flag = [&] { return load<int8_t>(player + kAlt) == 1 ? 8 : 1; };
        uint8_t code;
        switch (load<uint8_t>(team + kTeamPhase)) {
            case 6: {
                bool timed = false;
                if (load<int8_t>(player + kCurrentCode) == 0 && load<int8_t>(other + kOtherSlot) != 0 &&
                    (load<int8_t>(team + kTeamReady) == 1 || (altCode != 1 && altCode != 2 && altCode != 8))) {
                    timed = load<float>(timers() + kTimerValue) > kLateTimer ||
                            load<float>(timers() + kTimerValue2) > kLateTimer;
                }
                code = timed ? 4 : by_alt_flag();
                break;
            }
            case 3: code = 9; break;
            case 4: code = 10; break;
            default: code = by_alt_flag(); break;
        }
        actionCode = code;
        call::ai_pipeline_prepare_action(player, other, choice, widen_byte(static_cast<int8_t>(actionCode)));
    }
    if (load<int8_t>(player + kControlled) != 0 &&
        call::ai_action_vetoed(player, other, choice, widen_byte(static_cast<int8_t>(actionCode))) != 1) {
        store<uint32_t>(controller() + kControllerWord, 0);
        return 0;
    }

    const int8_t savedCode = load<int8_t>(player + kNextCode);
    const uint32_t savedLink = load<uint32_t>(player + kLink);
    uint32_t object = 0;
    uint8_t kind = mode == 1 ? 0 : load<uint8_t>(player + kCurrentCode);
    int32_t limit = kind == 0 || mode == 1 ? 2 : 1;
    call::player_action_latch_word_clear();
    int32_t pass = 0;
    if (limit > 0) {
        do {
            store<uint8_t>(player + kBusy, 1);
            const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player),
                                                                   widen_byte(static_cast<int8_t>(mode)), kind);
            store<uint8_t>(player + kBusy, 0);
            call::ai_pipeline_resolve_action_word(player, other, action, record,
                                                  choice);
            object = context_object(context, action.index());
            bool tryApply = true;
            if (call::ai_type_range_flag(other) == 1 && load<uint8_t>(object + kObjectFlag) == 1 &&
                load<float>(timers() + kTimerValue) > kRangeTimer &&
                load<uint32_t>(load<uint32_t>(context.address + kContextTimers) + kTimerOwner) !=
                    byte_word(other + kOtherSide)) {
                result = 0;
                tryApply = false;
            }
            if (tryApply && load<uint8_t>(object + kObjectFlag) == 1) {
                const uint8_t applied = static_cast<uint8_t>(call::ai_pipeline_apply_action(
                    player, other, record, action, widen_byte(choice.zone),
                    widen_byte(choice.half), widen_byte(static_cast<int8_t>(actionCode)), 1u));
                if (static_cast<int32_t>(applied) <= kMaxAppliedResult) {
                    result = 1;
                    break;
                }
            }
            if (tryApply) {
                const bool extraPass = load<int32_t>(player + kLink) == 43 && load<uint8_t>(player + kCount) == 4 &&
                                       load<uint8_t>(player + kNextCode) == 7;
                if (extraPass) {
                    ++limit;
                } else if (kRangeTimer > load<float>(timers() + kTimerValue) && kind == 0 &&
                           load<uint8_t>(object + kObjectType) == kObjectType8) {
                    const uint32_t count = load<uint8_t>(player + kCount);
                    const uint8_t code = load<uint8_t>(player + kNextCode);
                    if ((count == 5 && code != 77) || (count == 3 && code == 8)) {
                        ++limit;
                    } else if (count == 5 && code == 77) {
                        store<uint32_t>(controller() + kControllerWord, 0);
                        return 1;
                    }
                }
            }
            if (++pass >= limit) break;
        } while (true);
    }
    if (load<int8_t>(other + kOtherSlot) == 0) {
        const uint32_t flags = load<uint32_t>(context.address + kContextFlags + 4 * byte_word(other + kOtherTeam));
        const bool set = object != 0 && load<uint8_t>(object + kObjectClass) == 2 && result == 4;
        store<uint8_t>(flags + kSideFlag, set ? 1 : 0);
    }
    store<int8_t>(player + kNextCode, savedCode);
    store<uint32_t>(player + kLink, savedLink);
    store<uint8_t>(player + kCount, kRestoredCount);
    store<uint32_t>(controller() + kControllerWord, 0);
    return result;
}

// ai_attempt_phase6_action: the phase-6 action of ai_attempt_general_action. Up to one pass (two when the player's +197 code - the kind - is
// 0 or `mode` is 1; one more for the +68/+117/+199 state 43/4/7) runs the pipeline in `mode` (preparing with flag 1)
// and applies the action with flag 1; returns 1 as soon as the apply step's result byte is 0 or 1, else 0.
int32_t attempt_phase_action(uint32_t player, uint32_t other, uint32_t mode) {
    constexpr uint32_t kCurrentCode = 197, kNextCode = 199, kLink = 68, kCount = 117, kBusy = 127;
    constexpr uint8_t kMaxAppliedResult = 1;

    uint8_t kind = load<uint8_t>(player + kCurrentCode);
    int32_t pass = 0;
    ActionChoice choice;
    ActionWord action;
    int32_t limit = kind == 0 || (mode & 0xFF) == 1 ? 2 : 1;
    if (!(limit > 0)) return 0;
    do {
        store<uint8_t>(player + kBusy, 1);
        kind = load<uint8_t>(player + kCurrentCode);
        const uint32_t record = call::anim_key_dispatch(player, other, load<uint32_t>(player), mode, kind);
        store<uint8_t>(player + kBusy, 0);
        call::ai_pipeline_prepare_action(player, other, choice, 1u);
        call::ai_pipeline_resolve_action_word(player, other, action, record, choice);
        const uint8_t applied = static_cast<uint8_t>(
            call::ai_pipeline_apply_action(player, other, record, action, widen_byte(choice.zone),
                                           widen_byte(choice.half), 1u, 1u));
        if (static_cast<int32_t>(applied) <= kMaxAppliedResult) return 1;
        if (load<int32_t>(player + kLink) == 43 && load<uint8_t>(player + kCount) == 4 &&
            load<uint8_t>(player + kNextCode) == 7)
            ++limit;
        if (++pass >= limit) break;
    } while (true);
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05E3D0, ai_perform_requested_action, game::player::perform_requested_action)
VS2_GAME_FUNCTION(0x0C05E81A, ai_attempt_budgeted_action, game::player::attempt_budgeted_action)
VS2_GAME_FUNCTION(0x0C05EDB6, ai_attempt_general_action, game::player::attempt_general_action)
VS2_GAME_FUNCTION(0x0C05F0CC, ai_attempt_type24_action, game::player::attempt_type24_action)
VS2_GAME_FUNCTION(0x0C05FBF8, ai_attempt_support_actions, game::player::attempt_support_actions)
VS2_GAME_FUNCTION(0x0C05FDC4, ai_attempt_mark_action, game::player::attempt_mark_action)
VS2_GAME_FUNCTION(0x0C060268, ai_apply_paired_presets, game::player::apply_paired_presets)
VS2_GAME_FUNCTION(0x0C06066C, ai_apply_phase2_preset_action, game::player::apply_preset_action)
VS2_GAME_FUNCTION(0x0C060830, ai_attempt_pass_action, game::player::attempt_pass_action)
VS2_GAME_FUNCTION(0x0C06342A, ai_attempt_phase6_action, game::player::attempt_phase_action)
VS2_GAME_FUNCTION(0x0C063DEC, ai_attempt_code4_action, game::player::attempt_code4_action)
