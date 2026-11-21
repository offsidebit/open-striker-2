// The zone-cell action attempt of the per-player AI dispatcher: runs the action pipeline (anim_key_dispatch for the
// record, ai_pipeline_resolve_action_word for the action word, ai_pipeline_apply_action to apply it) with the
// choice bytes the zone cell helpers write for the player pair, and times the attempt against the team controller's
// schedule.
//
// `player` (r4) and `other` (r5) are the two records the dispatcher hands to every attempt (see
// motion/action_attempts.cpp); `other` names the team slot (+14) whose controller record (the context's +84 table)
// holds the schedule. The context (r14) is the match context.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDispatchKind = 0x0C0ED614;       // anim_key_dispatch(player, other, word, mode) + kind pointer
constexpr uint32_t kResolveAction = 0x0C0616AE;      // ai_pipeline_resolve_action_word(player, other, action, record)
constexpr uint32_t kApplyAction = 0x0C061078;        // ai_pipeline_apply_action(player, other, record, action)
constexpr uint32_t kAttemptPass = 0x0C060830;        // ai_attempt_pass_action(player, other): returns 1
constexpr uint32_t kZoneCellPair = 0x0C0625C2;       // ai_zone_cell_pair(player, other, out two bytes)
constexpr uint32_t kZoneCellPairOffset = 0x0C06263C; // ai_zone_cell_pair_offset(other, out two bytes, flag)

// Fields of `player`.
constexpr uint32_t kPlayerState = 138;               // byte: 75 always takes the scheduled branch

// Fields of `other`.
constexpr uint32_t kOtherTeamSlot = 14;              // s8: index into the context's controller table
constexpr uint32_t kOtherFlags = 24;                 // word: bit 8 enables the repeat test
constexpr uint32_t kOtherActionIndex = 68;           // s16: object index of the action in progress

// Fields of the controller record.
constexpr uint32_t kControllerKindType = 19;         // byte: 1 picks dispatch kind 5, anything else 6
constexpr uint32_t kControllerTriggered = 23;        // byte: set to 1 when the timed branch runs
constexpr uint32_t kControllerMode = 34;             // byte: 2 skips the exact-timing case
constexpr uint32_t kControllerActive = 52;           // word: non-zero allows the early, scaled attempt
constexpr uint32_t kControllerBusy = 56;             // word: zero allows the kind-6 re-dispatch
constexpr uint32_t kControllerPass = 61;             // byte: zero turns a scheduled attempt into a pass
constexpr uint32_t kControllerScheduled = 81;        // byte: non-zero takes the scheduled branch
constexpr uint32_t kControllerScale = 124;           // float: weight scale of the next applied action
constexpr uint32_t kControllerTick = 144;            // word: the tick the controller aims at

// Match context and object records.
constexpr uint32_t kContextWorld = 4;                // word: world record; its word +4 is the current tick
constexpr uint32_t kContextObjects = 56;             // table of object records by object index
constexpr uint32_t kContextControllers = 84;         // controller record per team slot
constexpr uint32_t kWorldTick = 4;
constexpr uint32_t kWorldNoLead = 24;                // word: zero adds the object's lead to the frame count
constexpr uint32_t kObjectClass = 16;                // byte: class 19 keeps its lead when the world word is zero
constexpr uint32_t kObjectLead = 96;                 // float: frames of lead (truncated)
constexpr uint32_t kObjectContactFrame = 116;        // float: frame of contact (truncated)

constexpr uint8_t kStateAlwaysScheduled = 75;
constexpr uint8_t kKindPair = 8;                     // initial kind byte
constexpr uint32_t kModeScheduled = 5, kModePlain = 0, kModeRetry = 6;
constexpr uint32_t kKindTypeA = 1, kKindA = 5, kKindB = 6;
constexpr uint8_t kClassKeepsLead = 19;
constexpr uint8_t kModeNoExact = 2;
constexpr uint32_t kSpecialIndex = 867;              // the object whose contact frame is taken as 22
constexpr int32_t kSpecialContactFrame = 22;
constexpr int32_t kEarlyWindow = 6;                  // frames before the contact frame that still count as on time
constexpr float kMaxScale = 0x1.e66666p+0f;          // game value 1.89999998
constexpr uint8_t kApplied = 1;

// Locals of the original's frame (r8..r13, pr and 36 bytes): the kind byte the dispatch reads (and may clear), a
// fixed choice pair, the choice pair the zone cell helpers write and the action word.
constexpr uint32_t kFrameBytes = 64;
constexpr uint32_t kKind = 0, kFixedChoice = 24, kChoice = 28, kAction = 32;

// A sign-extended byte as a pushed word (`mov.b @(...),rN` followed by `mov.l rN,@-r15`).
uint32_t byte_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }

// Integer arithmetic as the SH-4 does it: wrapping at 32 bits.
int32_t wrap_add(int32_t a, int32_t b) {
    return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
}

uint32_t object_of(ContextPointer context, uint32_t action) {
    return load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * action_index(action));
}

}  // namespace

// ai_attempt_zone_cell_action @0C060ADC. Always returns 1, except when a scheduled attempt is turned into a pass
// (the pass attempt's result is returned then).
//
// Scheduled branch (state 75 or the controller's +81 set): the pipeline runs with mode 5 on the offset cell pair; if
// it applied with a result above 1 it runs once more, mode 0, on the cell pair at the offset point.
//
// Otherwise the attempt is timed: `frames` counts the ticks to the controller's aim (+144) - or, when the world's
// word +24 is zero, the object's lead plus its contact frame - and `contact` is the contact frame of the object the
// pipeline resolved. With frames equal to contact (unless the controller's mode is 2) the controller's action is
// applied. With fewer frames than the contact needs (for mode 2: more than 6 fewer) and the controller active, it
// is applied with its weight scaled by (contact - 1) / max(frames - 1, 1), if that stays below 1.9. Attempts that do
// not apply there fall back to a mode-6 resolve over the offset cell pair. In every other case the plain dispatch's
// record is applied: on the cell pair when frames reach contact plus lead, else on the fixed choice pair (0, 1) -
// both skipped when `other` repeats the action in progress.
int32_t attempt_zone_cell_action(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;
    const uint32_t action = frame[kAction];
    store<uint8_t>(frame[kKind], kKindPair);
    const uint32_t controller =
        load<uint32_t>(ctx + kContextControllers + 4 * static_cast<uint32_t>(load<int8_t>(other + kOtherTeamSlot)));

    const auto dispatch = [&](uint32_t mode) {
        return call_game<uint32_t>(kDispatchKind, player, other, load<uint32_t>(player), mode);
    };
    const auto resolve = [&](uint32_t record) { call_game<void>(kResolveAction, player, other, action, record); };
    const auto apply = [&](uint32_t record) {
        return static_cast<uint8_t>(call_game<uint32_t>(kApplyAction, player, other, record, action));
    };
    // The apply step's usual stack arguments: the two choice bytes, then a mode and the wanted kind.
    const auto choice_apply_args = [&](uint32_t mode, uint32_t wanted) {
        return PushedWords{wanted, mode, byte_word(frame[kChoice + 1]), byte_word(frame[kChoice])};
    };

    if (load<uint8_t>(player + kPlayerState) == kStateAlwaysScheduled ||
        load<int8_t>(controller + kControllerScheduled) != 0) {
        if (load<int8_t>(controller + kControllerPass) == 0) return call_game<int32_t>(kAttemptPass, player, other);
        call_game<void>(kZoneCellPairOffset, other, frame[kChoice], 0u);
        {
            const PushedWords kindPointer{frame[kKind]};  // stays pushed for the resolve and apply steps
            const uint32_t record = dispatch(kModeScheduled);
            const PushedWords resolveArgs{8u, kModeScheduled, frame[kChoice]};
            resolve(record);
            const PushedWords applyArgs = choice_apply_args(0, 1);
            if (!(apply(record) > kApplied)) return 1;
        }
        {
            // This time the cell pair is looked up with the kind pointer already pushed.
            const PushedWords kindPointer{frame[kKind]};
            const uint32_t record = dispatch(kModeScheduled);
            call_game<void>(kZoneCellPairOffset, other, frame[kChoice], 1u);
            const PushedWords resolveArgs{8u, kModePlain, frame[kChoice]};
            resolve(record);
            const PushedWords applyArgs = choice_apply_args(0, 1);
            apply(record);
        }
        return 1;
    }

    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    int32_t frames =
        static_cast<int32_t>(load<uint32_t>(controller + kControllerTick) - load<uint32_t>(world + kWorldTick) + 1u);
    const uint32_t kind = load<uint8_t>(controller + kControllerKindType) == kKindTypeA ? kKindA : kKindB;

    call_game<void>(kZoneCellPair, player, other, frame[kChoice]);
    uint32_t pairRecord;   // record of the plain dispatch (mode 0)
    uint32_t cellRecord;   // record of the dispatch with the controller's kind
    uint32_t object;
    int32_t lead;
    {
        const PushedWords kindPointer{frame[kKind]};
        pairRecord = dispatch(kModePlain);
        const PushedWords resolveArgs{8u, 0u, frame[kChoice]};
        resolve(pairRecord);
        object = object_of(context, action);
        lead = static_cast<int32_t>(op_ftrc(load<float>(object + kObjectLead)));
        call_game<void>(kZoneCellPairOffset, other, frame[kChoice], 0u);
        const PushedWords kindPointer2{frame[kKind]};
        cellRecord = dispatch(kind);
        const PushedWords resolveArgs2{8u, kind, frame[kChoice]};
        resolve(cellRecord);
    }

    int32_t contact = static_cast<int32_t>(op_ftrc(load<float>(object_of(context, action) + kObjectContactFrame)));
    if (action_index(action) == kSpecialIndex) contact = kSpecialContactFrame;
    if (load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldNoLead) == 0) {
        if (load<uint8_t>(object + kObjectClass) != kClassKeepsLead) lead = 0;
        frames = wrap_add(lead, contact);
    }

    // Re-dispatch with kind 6 for a kind-5 controller that is not busy.
    const auto redispatch_if_idle = [&] {
        if (kind == kKindA && load<uint32_t>(controller + kControllerBusy) == 0) {
            const PushedWords kindPointer{frame[kKind]};
            cellRecord = dispatch(kModeRetry);
        }
    };
    // The fallback: a mode-6 resolve on the offset cell pair, applied without a wanted kind.
    const auto apply_retry = [&] {
        call_game<void>(kZoneCellPairOffset, other, frame[kChoice], 1u);
        const PushedWords resolveArgs{8u, kModeRetry, frame[kChoice]};
        resolve(cellRecord);
        const PushedWords applyArgs = choice_apply_args(0, 0);
        apply(cellRecord);
        return 1;
    };
    // A late attempt is skipped when `other` repeats the action already in progress.
    const auto repeats_action = [&] {
        const int32_t inProgress = load<int16_t>(other + kOtherActionIndex);
        return ((load<uint32_t>(other + kOtherFlags) >> 8) & 1) != 0 &&
               action_index(action) == static_cast<uint32_t>(inProgress);
    };

    const bool exactTiming = load<uint8_t>(controller + kControllerMode) != kModeNoExact;
    if (exactTiming && contact == frames) {
        // Exactly on time.
        store<uint8_t>(controller + kControllerTriggered, 1);
        if (load<int8_t>(controller + kControllerMode) == 0) {
            const PushedWords applyArgs = choice_apply_args(0, 1);
            if (apply(cellRecord) == kApplied) return 1;
        }
        redispatch_if_idle();
        return apply_retry();
    }
    // The mode byte is read once more before the comparison.
    const bool reachedContact = !exactTiming ||
                                load<uint8_t>(controller + kControllerMode) == kModeNoExact || frames >= contact;

    if (!reachedContact || !(frames >= wrap_add(contact, -kEarlyWindow))) {
        // Fewer frames left than the contact needs: apply with the weight scaled by contact / frames.
        store<uint8_t>(controller + kControllerTriggered, 1);
        bool applied = false;
        if (load<int8_t>(controller + kControllerMode) == 0 && load<uint32_t>(controller + kControllerActive) != 0) {
            frames = wrap_add(frames, -1);
            if (!(frames > 0)) frames = 1;
            const float scale = static_cast<float>(wrap_add(contact, -1)) / static_cast<float>(frames);
            // The original computes the scale in the float argument register; the apply step's weight may read it.
            g_cpu.fr.f[4] = scale;
            if (kMaxScale > scale) {
                store<float>(controller + kControllerScale, scale);
                const PushedWords applyArgs = choice_apply_args(0, 1);
                if (apply(cellRecord) == kApplied) {
                    applied = true;
                } else {
                    store<float>(controller + kControllerScale, 1.0f);
                }
            }
        }
        if (applied) return 1;
        redispatch_if_idle();
        return apply_retry();
    }

    if (frames >= wrap_add(contact, lead)) {
        // Late, within the window: the cell pair action of the plain dispatch.
        call_game<void>(kZoneCellPair, player, other, frame[kChoice]);
        {
            const PushedWords resolveArgs{8u, 0u, frame[kChoice]};
            resolve(pairRecord);
        }
        if (repeats_action()) return 1;
        const PushedWords applyArgs = choice_apply_args(0, 1);
        apply(pairRecord);
        return 1;
    }

    // Late but before the object's lead runs out: the fixed choice pair (0, 1).
    store<uint8_t>(frame[kFixedChoice], 0);
    store<uint8_t>(frame[kFixedChoice + 1], 1);
    {
        const PushedWords resolveArgs{8u, 0u, frame[kFixedChoice]};
        resolve(pairRecord);
    }
    if (repeats_action()) return 1;
    const PushedWords applyArgs{1u, 0u, 2u, 0u};
    apply(pairRecord);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C060ADC, ai_attempt_zone_cell_action, game::player::attempt_zone_cell_action)
