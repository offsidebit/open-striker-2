// The per-player AI dispatcher run every frame for every player: it settles whether the slot's state must be reset
// on entry, then tries the action attempts in a fixed order until one of them acts. Two orders exist: a short one
// while the match phase is 10 or 14 (or the profile's word +480 is set) and a long one otherwise, which first offers
// the partner action, the selector-driven action choice and the three deciders before the generic attempts.
//
// The routine takes the AI slot record (`slot`) and the player record (`player`); the player points at +0xD00 to
// its profile record and the match context (r14) holds the slot records of both sides at +84, indexed by the
// player's byte +14. Field meanings beyond what the tests show are not established; offsets are written out.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActiveStateTest = 0x0C05E1E2;      // ai_active_state_test(slot, player) -> 1 when active
constexpr uint32_t kResetOnStateEntry = 0x0C070378;    // ai_reset_on_state_entry(slot, player, flag)
constexpr uint32_t kPerformRequested = 0x0C05E3D0;     // ai_perform_requested_action(slot, player)
constexpr uint32_t kStartActionEntry = 0x0C05E624;     // ai_start_action_entry(slot, player)
constexpr uint32_t kTargetCodeAtLeast71 = 0x0C09CB84;  // player_target_action_code_ge_71(side slot)
constexpr uint32_t kAttemptPass = 0x0C060830;          // ai_attempt_pass_action(slot, player)
constexpr uint32_t kAttemptLinked = 0x0C060920;        // attempt used when the side slot's byte +45 is set
constexpr uint32_t kAttemptZoneCell = 0x0C060ADC;      // ai_attempt_zone_cell_action(slot, player)
constexpr uint32_t kAttemptGeneral = 0x0C05EDB6;       // ai_attempt_general_action(slot, player, mode)
constexpr uint32_t kAttemptBudgeted = 0x0C05E81A;      // ai_attempt_budgeted_action(slot, player, mode)
constexpr uint32_t kAttemptGoalHeading = 0x0C05F1F6;   // ai_attempt_goal_heading_action(slot, player)
constexpr uint32_t kTestFlags = 0x0C0E4C66;            // player_test_flags_0x18(player) -> 1 when set
constexpr uint32_t kTryPartner = 0x0C05F8CC;           // ai_try_partner_action(slot, player)
constexpr uint32_t kSelectAndRun = 0x0C05AC48;         // ai_select_and_run_action(slot, player)
constexpr uint32_t kTryActions = 0x0C0636AC;           // ai_try_actions(slot, player): the three deciders
constexpr uint32_t kStartStateOnce = 0x0C060F44;       // ai_start_state_once(slot, player)
constexpr uint32_t kPhase2Preset = 0x0C06066C;         // ai_apply_phase2_preset_action(slot, player)
constexpr uint32_t kAttemptType24 = 0x0C05F0CC;        // ai_attempt_type24_action(slot, player)
constexpr uint32_t kPairedPresets = 0x0C060268;        // ai_apply_paired_presets(slot, player)
constexpr uint32_t kPresetAfter479 = 0x0C060FC2;       // ai_apply_preset_after_action_479(slot, player)
constexpr uint32_t kAttemptMark = 0x0C05FDC4;          // ai_attempt_mark_action(slot, player)
constexpr uint32_t kTurnToPoint = 0x0C05FF6C;          // ai_step_turn_to_point(slot, player)
constexpr uint32_t kSupportActions = 0x0C05FBF8;       // ai_attempt_support_actions(slot, player)

// Match context (r14).
constexpr uint32_t kContextPhaseRecord = 52;  // word: record whose signed half-word +16 is the match phase
constexpr uint32_t kPhaseCode = 16;
constexpr uint32_t kContextSideSlots = 84;    // words: AI slot records by the player's byte +14

// AI slot record (also the layout of the side slots).
constexpr uint32_t kSlotDescriptor = 0;      // word: current descriptor; its byte +17 is the action code
constexpr uint32_t kSlotLinked = 4;          // word: linked descriptor
constexpr uint32_t kSlotNoTurn = 42;         // byte: blocks the late attempts when set
constexpr uint32_t kSlotEntryStart = 43;     // byte: 1 asks for an action entry to start
constexpr uint32_t kSlotLinkedSide = 19;     // byte (side slot): a linked action is running
constexpr uint32_t kSlotUseLinked = 45;      // byte (side slot): picks kAttemptLinked over the zone cell attempt
constexpr uint32_t kSlotReference = 60;      // word: compared with the profile's word +52
constexpr uint32_t kSlotRequest = 68;        // word: pending request, cleared to -1 after the attempts
constexpr uint32_t kSlotTeamIndex = 81;      // byte: compared with the profile's byte +65 (side slot: a flag)
constexpr uint32_t kSlotState = 83;          // byte: 0, 1 and 6 never reset on entry
constexpr uint32_t kSlotEnteredKind = 85;    // byte: kind the state was entered with
constexpr uint32_t kSlotDelay = 117;         // byte: set to 3 after the attempts
constexpr uint32_t kSlotLastCode = 137;      // byte
constexpr uint32_t kSlotCode = 138;          // byte: the slot's action code
constexpr uint32_t kSlotRequestedKind = 197; // byte: kind the next state asks for
constexpr uint32_t kSlotLinkedFlag = 208;    // byte: 1 while the linked descriptor is in use
constexpr uint32_t kSlotDirectionFlag = 221; // byte: flips the expected turn mode

// Descriptors.
constexpr uint32_t kDescriptorCode = 17;     // byte
constexpr uint32_t kDescriptorKind = 24;     // byte
constexpr uint32_t kDescriptorMode = 100;    // word: 12 or 16
constexpr uint32_t kDescriptorBusy = 136;    // word

// Player record.
constexpr uint32_t kPlayerControlled = 13;   // signed byte: non-zero skips the opening attempts
constexpr uint32_t kPlayerSide = 14;         // signed byte: index into the context's side slots
constexpr uint32_t kPlayerWord44 = 44;       // word
constexpr uint32_t kPlayerWord48 = 48;       // word
constexpr uint32_t kPlayerStance = 68;       // signed half-word
constexpr uint32_t kPlayerProfile = 0xD00;   // word: profile record

// Profile record.
constexpr uint32_t kProfileKind = 24;        // byte: 1..4 are copied into the slot's requested kind
constexpr uint32_t kProfileMode = 28;        // word: 3 forces a reset
constexpr uint32_t kProfileReference = 52;   // word
constexpr uint32_t kProfileTeamIndex = 65;   // signed byte
constexpr uint32_t kProfileBusy = 476;       // word: while set, codes below 71 skip the whole dispatcher
constexpr uint32_t kProfileShortOrder = 480; // word: selects the short attempt order
constexpr uint32_t kProfileResetArmed = 964; // byte: 1 lets a state reset on entry

constexpr uint8_t kFirstPlainCode = 71;      // codes from here on are not ordinary actions
constexpr int16_t kPhaseRestart = 10, kPhaseKickOff = 14;
constexpr uint8_t kStateIdle = 0, kStateWaiting = 1, kStateHeld = 6;
constexpr uint8_t kEnteredKindSeven = 7;
constexpr int32_t kModeLeft = 12, kModeRight = 16;
constexpr int32_t kNoRequest = -1;
constexpr uint8_t kDelayAfterAttempts = 3;

uint32_t profile_of(uint32_t player) { return load<uint32_t>(player + kPlayerProfile); }

uint32_t phase_record(ContextPointer context) { return load<uint32_t>(context.address + kContextPhaseRecord); }

uint32_t side_slot(uint32_t player, ContextPointer context) {
    const int32_t side = load<int8_t>(player + kPlayerSide);
    return load<uint32_t>(context.address + kContextSideSlots + 4 * static_cast<uint32_t>(side));
}

bool reset(uint32_t slot, uint32_t player) {
    call_game(kResetOnStateEntry, slot, player, 0u);
    return true;
}

// A held state other than 0, 1 and 6 resets when the profile arms it.
bool reset_armed_state(uint32_t slot, uint32_t player) {
    const uint32_t profile = profile_of(player);
    const uint8_t state = load<uint8_t>(slot + kSlotState);
    if (state == kStateHeld || state == kStateIdle || state == kStateWaiting) return false;
    if (load<uint8_t>(profile + kProfileResetArmed) != 1) return false;
    return reset(slot, player);
}

// The state resets when the kind it was entered with differs from the requested one (kind 7 counts as a request
// for kind 0) unless the linked descriptor of kind 1 is in use and the profile's mode is not 3; in the kick-off
// phase any entered kind resets.
bool reset_changed_kind(uint32_t slot, uint32_t player, ContextPointer context) {
    const uint8_t entered = load<uint8_t>(slot + kSlotEnteredKind);
    const uint8_t requested = load<uint8_t>(slot + kSlotRequestedKind);
    if (entered != requested && !(entered == kEnteredKindSeven && requested == 0)) {
        if (load<int8_t>(slot + kSlotLinkedFlag) == 0) return reset(slot, player);
        if (load<uint8_t>(load<uint32_t>(slot + kSlotLinked) + kDescriptorKind) != 1) return reset(slot, player);
        if (load<int32_t>(profile_of(player) + kProfileMode) == 3) return reset(slot, player);
    }
    if (load<int16_t>(phase_record(context) + kPhaseCode) == kPhaseKickOff &&
        load<int8_t>(slot + kSlotEnteredKind) != 0) {
        return reset(slot, player);
    }
    return false;
}

// A linked turn (code 12 descriptor in mode 12 or 16, not busy) resets when its mode does not match the side the
// profile's reference lies on.
bool reset_linked_turn(uint32_t slot, uint32_t player) {
    const uint32_t profile = profile_of(player);
    if (load<uint8_t>(slot + kSlotLinkedFlag) != 1) return false;
    if (static_cast<int32_t>(load<uint8_t>(slot + kSlotTeamIndex)) == load<int8_t>(profile + kProfileTeamIndex)) {
        return false;
    }
    const uint32_t linked = load<uint32_t>(slot + kSlotLinked);
    const int32_t mode = load<int32_t>(linked + kDescriptorMode);
    if (load<uint8_t>(linked + kDescriptorCode) != 12) return false;
    if (load<int32_t>(linked + kDescriptorBusy) != 0) return false;
    if (mode != kModeRight && mode != kModeLeft) return false;

    const int16_t offset = static_cast<int16_t>(load<uint32_t>(profile + kProfileReference) -
                                                load<uint32_t>(slot + kSlotReference));
    const int32_t direction = offset >= 0 ? 1 : -1;
    const uint8_t flipped = load<uint8_t>(slot + kSlotDirectionFlag);
    const bool right = (mode == kModeRight && flipped == 0) || (mode == kModeLeft && flipped == 1);
    const int32_t expected = right ? kModeRight : kModeLeft;
    if (direction == 1 && expected == kModeRight) return reset(slot, player);
    if (direction == -1 && expected == kModeLeft) return reset(slot, player);
    return false;
}

// The opening attempts of both orders: a pass, the linked attempt or the zone cell attempt, depending on the side
// slot. Returns the attempt's result, or 1 when the slot's codes ask for nothing yet.
int32_t opening_attempt(uint32_t slot, uint32_t player, uint32_t side) {
    if (load<int8_t>(player + kPlayerControlled) != 0) return 0;
    if (load<uint8_t>(load<uint32_t>(side + kSlotLinked) + kDescriptorKind) != 8) return 0;
    if (call_game<int32_t>(kTargetCodeAtLeast71, side) == 0 && load<uint8_t>(slot + kSlotCode) != 1) return 0;

    if (load<uint8_t>(slot + kSlotLinkedFlag) == 1 && load<int8_t>(side + kSlotLinkedSide) == 0) {
        const uint8_t lastCode = load<uint8_t>(slot + kSlotLastCode);
        if (load<uint8_t>(slot + kSlotCode) != 80 && lastCode != 1 && lastCode != 19) return 1;
    }
    bool pass = load<int8_t>(side + kSlotLinkedSide) == 0;
    if (!pass) {
        pass = load<uint8_t>(slot + kSlotCode) > 75 && load<int8_t>(side + kSlotTeamIndex) == 0;
        if (!pass) {
            pass = load<uint8_t>(slot + kSlotCode) < kFirstPlainCode && load<int16_t>(player + kPlayerStance) != 1;
        }
    }
    if (pass) return call_game<int32_t>(kAttemptPass, slot, player);
    if (load<int8_t>(side + kSlotUseLinked) != 0) return call_game<int32_t>(kAttemptLinked, slot, player);
    return call_game<int32_t>(kAttemptZoneCell, slot, player);
}

bool attempt(uint32_t address, uint32_t slot, uint32_t player) {
    return call_game<int32_t>(address, slot, player) != 0;
}

bool attempt_mode(uint32_t address, uint32_t slot, uint32_t player, uint32_t mode) {
    return call_game<int32_t>(address, slot, player, mode) != 0;
}

bool flags_set(uint32_t player) { return call_game<int32_t>(kTestFlags, player) == 1; }

}  // namespace

void player_attempt_dispatcher(uint32_t slot, uint32_t player, ContextPointer context) {
    GuestFrame frame(32);  // r8-r13, pr and one local word
    const uint32_t profile = profile_of(player);
    const bool active = call_game<int32_t>(kActiveStateTest, slot, player) == 1;
    if (load<int32_t>(profile + kProfileBusy) != 0 &&
        load<uint8_t>(load<uint32_t>(slot + kSlotDescriptor) + kDescriptorCode) < kFirstPlainCode) {
        return;
    }

    if (active && load<uint8_t>(slot + kSlotLinkedFlag) == 1) {
        if (!reset_armed_state(slot, player) && !reset_changed_kind(slot, player, context)) {
            reset_linked_turn(slot, player);
        }
    }

    // Kinds 1..4 of the profile become the requested kind while none is pending and the player's words +44 and +48
    // differ.
    if (load<int8_t>(slot + kSlotLinkedFlag) == 0 &&
        load<uint32_t>(player + kPlayerWord44) != load<uint32_t>(player + kPlayerWord48)) {
        const uint8_t kind = load<uint8_t>(profile + kProfileKind);
        if (kind == 1 || kind == 2 || kind == 3 || kind == 4) {
            if (load<int8_t>(slot + kSlotRequestedKind) == 0) {
                store<int8_t>(slot + kSlotRequestedKind, load<int8_t>(profile + kProfileKind));
            }
        }
    }

    do {  // every way out of the attempts ends with the clean-up below
        if (call_game<int32_t>(kPerformRequested, slot, player) != 0) break;
        if (load<int8_t>(slot + kSlotEntryStart) == 1) {
            call_game(kStartActionEntry, slot, player);
            break;
        }

        const int16_t phase = load<int16_t>(phase_record(context) + kPhaseCode);
        const bool shortOrder = phase == kPhaseRestart || phase == kPhaseKickOff ||
                                load<int32_t>(profile_of(player) + kProfileShortOrder) != 0;
        if (shortOrder) {
            if (!active) break;
            if (opening_attempt(slot, player, side_slot(player, context)) == 0 &&
                !attempt_mode(kAttemptGeneral, slot, player, 0)) {
                call_game(kAttemptGoalHeading, slot, player);
            }
            if (!flags_set(player)) break;
            if (attempt_mode(kAttemptGeneral, slot, player, 1)) break;
            call_game(kSupportActions, slot, player);
            break;
        }

        if (active) {
            if (opening_attempt(slot, player, side_slot(player, context)) == 0) {
                if (!attempt(kTryPartner, slot, player) && !attempt(kSelectAndRun, slot, player) &&
                    !attempt(kTryActions, slot, player) && !attempt(kStartStateOnce, slot, player) &&
                    !attempt_mode(kAttemptBudgeted, slot, player, 0) &&
                    !attempt_mode(kAttemptGeneral, slot, player, 0)) {
                    call_game(kAttemptGoalHeading, slot, player);
                }
            }
            if (!attempt(kPhase2Preset, slot, player) && !attempt(kAttemptType24, slot, player) &&
                !attempt(kPairedPresets, slot, player)) {
                call_game(kPresetAfter479, slot, player);
            }
        }

        if (!flags_set(player)) break;
        if (load<uint8_t>(slot + kSlotCode) == 1 && load<uint8_t>(slot + kSlotLinkedFlag) == 1) break;
        if (load<int8_t>(slot + kSlotNoTurn) != 0) break;
        if (attempt(kAttemptMark, slot, player)) break;
        if (attempt(kTurnToPoint, slot, player)) break;
        if (attempt_mode(kAttemptBudgeted, slot, player, 1)) break;
        if (attempt_mode(kAttemptGeneral, slot, player, 1)) break;
        call_game(kSupportActions, slot, player);
    } while (false);

    store<int32_t>(slot + kSlotRequest, kNoRequest);
    store<uint8_t>(slot + kSlotDelay, kDelayAfterAttempts);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05DC4C, ai_player_attempt_dispatcher, game::player::player_attempt_dispatcher)
