// The timed-contact action attempt of the per-player AI dispatcher (the one it runs instead of the zone-cell attempt
// when the side slot's byte +45 is set): one pipeline run (anim_key_dispatch, ai_pipeline_resolve_action_word,
// ai_pipeline_apply_action) on the offset zone cell pair, with the number of frames the team controller has left
// before its scheduled tick compared with the frame of contact of the resolved action's object.
//
// `player` (r4) and `other` (r5) are the two records the dispatcher hands to every attempt; `other` names the team
// slot (+14) whose controller record (the context's +84 table) holds the schedule. The context (r14) is the match
// context.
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
constexpr uint32_t kZoneCellPairOffset = 0x0C06263C; // ai_zone_cell_pair_offset(other, out two bytes, flag)

// Fields of `other`.
constexpr uint32_t kOtherTeamSlot = 14;              // s8: index into the context's controller table
constexpr uint32_t kOtherFlags = 24;                 // word: bit 8 enables the repeat test
constexpr uint32_t kOtherActionIndex = 68;           // s16: object index of the action in progress

// Fields of the controller record.
constexpr uint32_t kControllerKindType = 19;         // byte: 1 picks dispatch kind 5, anything else 6
constexpr uint32_t kControllerTimed = 46;            // s8: zero applies the action without timing it
constexpr uint32_t kControllerWaitFrames = 47;       // byte: frames left, noted when the scale is capped
constexpr uint32_t kControllerScale = 124;           // float: weight scale of the next applied action
constexpr uint32_t kControllerTick = 144;            // word: the tick the controller aims at

// Match context and object records.
constexpr uint32_t kContextWorld = 4;                // word: world record; its word +4 is the current tick
constexpr uint32_t kContextObjects = 56;             // table of object records by object index
constexpr uint32_t kContextControllers = 84;         // controller record per team slot
constexpr uint32_t kWorldTick = 4;
constexpr uint32_t kObjectContactFrame = 116;        // float: frame of contact

constexpr uint8_t kKindPair = 8;                     // initial kind byte
constexpr uint32_t kResolveTag = 8;                  // first pushed word of every resolve step
constexpr uint32_t kModePlain = 0;
constexpr uint32_t kKindTypeA = 1, kKindA = 5, kKindB = 6;
constexpr uint32_t kRepeatFlagShift = 8;
constexpr float kScaleSteps = 100.0f;                // the scale is rounded up to hundredths
constexpr float kMaxScale = 0x1.e66666p+0f;          // game value 1.89999998 (0x3FF33333)

// Locals of the original's frame (r8..r13, fr15, pr and 16 bytes): the kind byte the dispatch reads (and may
// clear), a fixed choice pair, the choice pair the zone cell helper writes and the action word.
constexpr uint32_t kFrameBytes = 48;
constexpr uint32_t kKind = 0, kFixedChoice = 4, kChoice = 8, kAction = 12;

// A sign-extended byte as a pushed word (`mov.b @(...),rN` followed by `mov.l rN,@-r15`).
uint32_t byte_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }

}  // namespace

// ai_attempt_timed_contact_action @0C060920: always returns 1.
//
// The controller's kind type picks dispatch kind 5 or 6; the record of that dispatch is resolved on the offset cell
// pair. A controller with byte +46 clear applies it at once (no wanted kind). Otherwise, with `frames` = the
// controller's tick - the current tick + 1 and `contact` the object's frame of contact (both floats):
// * frames > contact: a plain dispatch is resolved on the fixed choice pair (0, 1) and applied, unless `other`
//   repeats the action in progress;
// * frames == contact: the record is applied, wanted kind 1;
// * otherwise the controller's weight scale becomes (contact - 1) / max(frames - 1, 1), rounded up to hundredths,
//   and the record is applied with wanted kind 1 - or, when the scale is not below 1.9, the scale is capped at 1.9,
//   the frames left are noted in byte +47 and the record is applied without a wanted kind.
// The contact frame and the scale are computed in the float argument register, which ai_pipeline_apply_action's
// weight may read: both are mirrored there where the original writes them.
int32_t attempt_timed_contact_action(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;
    const uint32_t action = frame[kAction];
    store<uint8_t>(frame[kKind], kKindPair);
    const uint32_t controller =
        load<uint32_t>(ctx + kContextControllers + 4 * static_cast<uint32_t>(load<int8_t>(other + kOtherTeamSlot)));
    const uint32_t world = load<uint32_t>(ctx + kContextWorld);
    float frames =
        static_cast<float>(static_cast<int32_t>(load<uint32_t>(controller + kControllerTick) -
                                                load<uint32_t>(world + kWorldTick) + 1u));
    const uint32_t kind = load<uint8_t>(controller + kControllerKindType) == kKindTypeA ? kKindA : kKindB;

    const auto dispatch = [&](uint32_t mode) {
        return call_game<uint32_t>(kDispatchKind, player, other, load<uint32_t>(player), mode);
    };
    const auto resolve = [&](uint32_t record) { call_game<void>(kResolveAction, player, other, action, record); };
    const auto apply = [&](uint32_t record) { call_game<void>(kApplyAction, player, other, record, action); };
    // The apply step's usual stack arguments: the two choice bytes, then a mode and the wanted kind.
    const auto choice_apply_args = [&](uint32_t wanted) {
        return PushedWords{wanted, kModePlain, byte_word(frame[kChoice + 1]), byte_word(frame[kChoice])};
    };

    uint32_t record;
    {
        const PushedWords kindPointer{frame[kKind]};  // stays pushed for the cell lookup and the resolve step
        record = dispatch(kind);
        call_game<void>(kZoneCellPairOffset, other, frame[kChoice], 0u);
        const PushedWords resolveArgs{kResolveTag, kind, frame[kChoice]};
        resolve(record);
    }

    uint32_t wanted = 0;
    if (load<int8_t>(controller + kControllerTimed) != 0) {
        const uint32_t objects = load<uint32_t>(ctx + kContextObjects);
        const float contact = load<float>(load<uint32_t>(objects + 4 * action_index(action)) + kObjectContactFrame);
        g_cpu.fr.f[4] = contact;
        if (frames > contact) {
            uint32_t plainRecord;
            {
                const PushedWords kindPointer{frame[kKind]};
                plainRecord = dispatch(kModePlain);
                store<uint8_t>(frame[kFixedChoice], 0);
                store<uint8_t>(frame[kFixedChoice + 1], 1);
                const PushedWords resolveArgs{kResolveTag, kModePlain, frame[kFixedChoice]};
                resolve(plainRecord);
            }
            // Skipped when `other` repeats the action already in progress.
            const bool repeatTest = ((load<uint32_t>(other + kOtherFlags) >> kRepeatFlagShift) & 1) != 0;
            if (repeatTest) {
                const int32_t inProgress = load<int16_t>(other + kOtherActionIndex);
                if (action_index(action) == static_cast<uint32_t>(inProgress)) return 1;
            }
            const PushedWords applyArgs{1u, 0u, 2u, 0u};
            apply(plainRecord);
            return 1;
        }
        wanted = 1;
        if (!(frames == contact)) {
            frames = frames - 1.0f;
            if (!(frames > 0.0f)) frames = 1.0f;
            const float ratio = (contact - 1.0f) / frames * kScaleSteps;
            const float scale = static_cast<float>(static_cast<int32_t>(op_ftrc(ratio) + 1u)) / kScaleSteps;
            g_cpu.fr.f[4] = scale;
            if (kMaxScale > scale) {
                store<float>(controller + kControllerScale, scale);
            } else {
                const uint32_t framesLeft = op_ftrc(frames);
                store<float>(controller + kControllerScale, kMaxScale);
                store<uint8_t>(controller + kControllerWaitFrames, static_cast<uint8_t>(framesLeft));
                wanted = 0;
            }
        }
    }
    const PushedWords applyArgs = choice_apply_args(wanted);
    apply(record);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C060920, ai_attempt_timed_contact_action, game::player::attempt_timed_contact_action)
