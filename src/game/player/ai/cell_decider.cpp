// The first action decider of ai_try_actions. In situations 1 and 2 (ai_situation_code) it looks at the ball's
// point on the match track a few frames ahead (6 while the slot's code +137 is 1, else the steps until the entry
// plus 12), takes the direction from the slot's context point to it and from the team partner to it, looks up the
// value (one of eight, 1..8) of the entry's cell word and moves it around the eight values: three steps by the side
// of the slot's turn when both directions agree within 30 degrees, else up to two by how far the ball point lies to
// the side of the player's heading. The value and a flag form the prepared pair the action pipeline resolves and
// applies; with the AI record's stage (+24) at 4 an attempt with the flag clear comes first.
//
// Takes the AI slot record (`slot`) and the player record (`player`). Field meanings beyond what the tests show are
// not established; offsets are written out.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSituationCode = 0x0C06459A;   // ai_situation_code(slot, player) -> 0..3 in the low byte
constexpr uint32_t kStepsUntilEntry = 0x0C0686AE; // ai_steps_until_entry(slot, player) -> steps
constexpr uint32_t kTrackPoint = 0x0C071E08;      // match_track_point(world, frames, out point) -> 0 when none
constexpr uint32_t kCopyContextPoint = 0x0C068958; // ai_copy_context_point(out point, slot, player, 0)
constexpr uint32_t kCellValue = 0x0C0E16AA;       // map_cell_lookup_value(cell) -> value in the low byte
constexpr uint32_t kDispatchKind = 0x0C0ED614;    // anim_key_dispatch(slot, player, entry, 0) + kind pointer
constexpr uint32_t kResolveAction = 0x0C0616AE;   // ai_pipeline_resolve_action_word(slot, player, action, record)
constexpr uint32_t kApplyAction = 0x0C061078;     // ai_pipeline_apply_action(slot, player, record, action) + 4 words
constexpr uint32_t kLinkedFacing = 0x0C064864;    // ai_linked_facing_check(player) -> non-zero when far

// Match context (r14).
constexpr uint32_t kContextAngle = 0;             // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4, kContextTeams = 76, kContextPlayers = 196;
constexpr uint32_t kTeamPartner = 776;            // word: number of the team's partner player

// AI slot record.
constexpr uint32_t kSlotEntry = 0;                // word: entry (word +84 its cell)
constexpr uint32_t kEntryCell = 84;
constexpr uint32_t kSlotHeading = 52;             // word
constexpr uint32_t kSlotByte133 = 133, kSlotCode137 = 137, kSlotActionCode = 199;
constexpr uint32_t kSlotWord272 = 272;            // signed word

// Player record.
constexpr uint32_t kPlayerNumber = 12, kPlayerTeamSlot = 14, kPlayerPartnerTeam = 15;
constexpr uint32_t kPlayerFlags = 24;             // word: bit 1 mirrors the cell
constexpr uint32_t kPlayerHeading = 44;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiStage = 24;

// A direction as the game keeps it: x, z and a flag that is negative while the angle at +12 still has to be computed.
constexpr uint32_t kDirectionX = 0, kDirectionZ = 4, kDirectionFlag = 8, kDirectionAngle = 12;

constexpr uint8_t kNextCode = 20;                 // the slot's action code while the decider runs
constexpr uint16_t kAgreeWindow = 5461;           // 30 degrees
constexpr uint8_t kCellCount = 8;
constexpr uint8_t kStageForward = 4;
constexpr uint8_t kAppliedDone = 1, kAppliedRejected = 3;
constexpr float kMinusZero = -0.0f;
constexpr float kMinSquare = 0x1.AD7F28p-24f;     // 9.99999941e-08 (0x33D6BF94)
constexpr float kTrackLead = 12.0f;

uint32_t widen(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

// ai_action_decider_first @0C063790 (see the file comment). Returns 1 when an action was applied, else 0 with the
// slot's action code put back (except when the situation does not apply at all).
//
// The apply step weighs some actions by whatever float its caller left in the first float argument register, so
// every value the original leaves there between calls is mirrored into it.
int32_t action_decider_first(uint32_t slot, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(120);   // r8-r13, pr and 92 bytes of locals
    const uint32_t kindByte = frame[0];        // dispatch kind (0)
    const uint32_t contextPoint = frame[36];   // x, z of the slot's context point
    const uint32_t partnerDirection = frame[44];
    const uint32_t ballDirection = frame[60];
    const uint32_t trackPoint = frame[76];     // x, z of the ball on the match track
    const uint32_t prepared = frame[84];       // the prepared pair: cell value and flag
    const uint32_t action = frame[88];
    const auto set_float_argument = [](float value) { g_cpu.fr.f[4] = value; };

    store<uint8_t>(kindByte, 0);
    const int8_t savedCode = load<int8_t>(slot + kSlotActionCode);
    store<uint8_t>(prepared + 1, 0);
    store<uint8_t>(prepared, 1);
    const uint8_t situation = static_cast<uint8_t>(call_game<uint32_t>(kSituationCode, slot, player));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    if (situation != 1 && situation != 2) return 0;
    const auto give_up = [&]() {
        store<int8_t>(slot + kSlotActionCode, savedCode);
        return 0;
    };

    set_float_argument(0.0f);
    store<float>(trackPoint, 0.0f);
    store<float>(trackPoint + 4, 0.0f);
    uint32_t frames = 6;
    if (load<uint8_t>(slot + kSlotCode137) != 1) {
        const int32_t steps = call_game<int32_t>(kStepsUntilEntry, slot, player);
        frames = op_ftrc(static_cast<float>(steps) + kTrackLead);
    }
    if (call_game<uint32_t>(kTrackPoint, load<uint32_t>(ctx + kContextWorld), frames, trackPoint) == 0)
        return give_up();
    call_game(kCopyContextPoint, contextPoint, slot, player, 0u);

    // The ball point seen from the context point and from the team partner (by the player's byte +15).
    store<float>(ballDirection + kDirectionX, load<float>(trackPoint) - load<float>(contextPoint));
    store<float>(ballDirection + kDirectionZ, load<float>(trackPoint + 4) - load<float>(contextPoint + 4));
    store<float>(ballDirection + kDirectionFlag, -1.0f);
    const uint32_t partnerTeam =
        load<uint32_t>(ctx + kContextTeams + 4 * widen(load<int8_t>(player + kPlayerPartnerTeam)));
    const uint32_t partner = load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(partnerTeam + kTeamPartner));
    store<float>(partnerDirection + kDirectionX, load<float>(trackPoint) - load<float>(partner + kPlayerX));
    store<float>(partnerDirection + kDirectionZ, load<float>(trackPoint + 4) - load<float>(partner + kPlayerZ));
    store<float>(partnerDirection + kDirectionFlag, -1.0f);
    set_float_argument(1.0f);

    const uint32_t entryCell = load<uint32_t>(load<uint32_t>(slot + kSlotEntry) + kEntryCell);
    const uint32_t cell = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) == 0 ? entryCell : 0u - entryCell;

    const auto angle_of = [&](uint32_t direction) -> uint32_t {
        if (0.0f > load<float>(direction + kDirectionFlag)) {
            const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
            return call_game<uint32_t>(angleFunction, load<float>(direction + kDirectionX) + kMinusZero,
                                       load<float>(direction + kDirectionZ) + kMinusZero) &
                   0xFFFF;
        }
        return load<uint32_t>(direction + kDirectionAngle);
    };
    // The partner's angle less the ball's, as a signed half-word; the second angle is computed with the first
    // one pushed on the stack.
    const auto angle_difference = [&]() {
        const uint32_t partnerAngle = angle_of(partnerDirection);
        uint32_t ballAngle;
        {
            PushedWords savedAngle{partnerAngle};
            ballAngle = angle_of(ballDirection);
        }
        return static_cast<int32_t>(static_cast<int16_t>(partnerAngle - ballAngle));
    };
    // Both angles are computed again for the magnitude.
    const int32_t magnitude = angle_difference() >= 0 ? angle_difference() : -angle_difference();
    const bool directionsAgree = static_cast<int32_t>(static_cast<uint32_t>(magnitude) & 0xFFFF) < kAgreeWindow;

    store<uint8_t>(prepared, static_cast<uint8_t>(call_game<uint32_t>(kCellValue, cell)));
    const int8_t cellValue = load<int8_t>(prepared);
    if (cellValue == 0) return give_up();

    // A player who is not his team's partner only goes on when the directions disagree.
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * widen(load<int8_t>(player + kPlayerTeamSlot)));
    if (load<uint32_t>(team + kTeamPartner) != widen(load<int8_t>(player + kPlayerNumber)) && directionsAgree) {
        return give_up();
    }

    const int32_t turn = static_cast<int16_t>(angle_of(ballDirection) - load<uint32_t>(slot + kSlotHeading));
    int32_t neighbour = load<uint8_t>(prepared);
    store<uint8_t>(prepared + 1, 0);
    store<uint8_t>(slot + kSlotActionCode, kNextCode);
    uint32_t record;
    {
        PushedWords kindPointer{kindByte};
        record = call_game<uint32_t>(kDispatchKind, slot, player, load<uint32_t>(slot + kSlotEntry), 0u);
    }
    if (directionsAgree) {
        neighbour += turn >= 0 ? 3 : -3;
    } else {
        // How far the ball point lies to the side of the player's heading, in units of the distance to it.
        const int32_t offHeading =
            static_cast<int16_t>(angle_of(ballDirection) - load<uint32_t>(player + kPlayerHeading));
        float distance = load<float>(ballDirection + kDirectionFlag);
        if (0.0f > distance) {
            const float x = load<float>(ballDirection + kDirectionX), z = load<float>(ballDirection + kDirectionZ);
            const float squared = x * x + z * z;
            distance = kMinSquare > squared ? 0.0f : std::sqrt(x * x + z * z);
        }
        set_float_argument(distance);
        const float side = math::fsca_sin_cos(static_cast<uint32_t>(offHeading) & 0xFFFF).sin * distance;
        if (side > 0.375f)
            neighbour += 2;
        else if (side > 0.125f)
            neighbour += 1;
        else if (side > -0.125f)
            neighbour += 0;
        else if (side > -0.375f)
            neighbour -= 1;
        else
            neighbour -= 2;
    }
    // The eight values wrap around.
    if (neighbour > 0) {
        if (neighbour > kCellCount) neighbour += 256 - kCellCount;
    } else {
        neighbour += kCellCount;
    }
    store<uint8_t>(prepared, static_cast<uint8_t>(neighbour));

    const uint32_t stageRecord = load<uint32_t>(player + kPlayerAi);
    // Resolves the action for the prepared pair; when the action has no object and the directions disagree, once
    // more with the plain cell value. Returns the action's object index.
    const auto resolve = [&]() {
        const auto resolve_once = [&]() {
            PushedWords choice{widen(load<int8_t>(kindByte)), 0u, prepared};
            call_game(kResolveAction, slot, player, action, record);
        };
        resolve_once();
        if (!directionsAgree && bitfield_extract_s16(action, kActionIndexField) == 0) {
            store<int8_t>(prepared, cellValue);
            resolve_once();
        }
        return bitfield_extract_s16(action, kActionIndexField) & 0xFFFF;
    };
    const auto apply = [&](uint32_t mode) {
        PushedWords applyArguments{mode, 0u, widen(load<int8_t>(prepared + 1)), widen(load<int8_t>(prepared))};
        return static_cast<uint8_t>(call_game<uint32_t>(kApplyAction, slot, player, record, action));
    };
    // The second apply (mode 2) after a refused first one: while the slot's word +272 is below 4, its code +137 is
    // 2, the entry's cell is 0 and the linked player faces away.
    const auto second_apply_allowed = [&]() {
        return load<int32_t>(slot + kSlotWord272) < 4 && load<uint8_t>(slot + kSlotCode137) == 2 &&
               load<uint32_t>(load<uint32_t>(slot + kSlotEntry) + kEntryCell) == 0 &&
               call_game<uint32_t>(kLinkedFacing, player) != 0;
    };
    const auto succeed = [&](uint32_t stageOwner) {
        if (load<uint8_t>(stageOwner + kAiStage) != kStageForward) store<uint8_t>(slot + kSlotByte133, 1);
        return 1;
    };

    if (load<uint8_t>(stageRecord + kAiStage) == kStageForward) {
        // With the prepared flag clear first.
        if (resolve() == 0) return give_up();
        const uint8_t applied = apply(1);
        if (applied == kAppliedRejected) return give_up();
        if (applied == kAppliedDone) return succeed(stageRecord);
        if (applied == 0 && second_apply_allowed()) {
            apply(2);
            return succeed(stageRecord);
        }
    }

    store<uint8_t>(prepared + 1, 1);
    if (resolve() == 0) return give_up();
    const uint8_t applied = apply(1);
    if (applied == 0 && second_apply_allowed()) {
        apply(2);
        return succeed(ai);
    }
    if (applied == kAppliedDone) return succeed(ai);
    return give_up();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C063790, ai_action_decider_first, game::player::action_decider_first)
