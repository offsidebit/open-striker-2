// The last stage of the AI action pipeline (see action_pipeline.cpp): an action word chosen for a player is applied
// to his AI slot record. The stage
//
// * builds a candidate from the action word - its object index and mode, its side bit, a weight and a flag of the
//   object record - in a 14-byte block on the stack that the contact tests may change;
// * for objects of kind 1 or 2 tests the contact (ai_test_option_contact) or the target move
//   (ai_evaluate_target_move), whose result becomes the slot's state byte +117 (3 until then);
// * if the player may take the action (ai_action_allowed), copies the candidate and the action's parameters into
//   the slot, sets the action's reach (player_set_value_4a4_clear_flag_100), settles the state block +276 and marks
//   the contact; otherwise only the object index is kept in +68.
//
// Returns the state byte +117 (sign-extended); callers compare it with 1 ("applied").
//
// The weight of objects that are not of kind 20 comes from ai_action_weight, which on some paths reads the float
// argument register this stage was entered with: the stage never writes it before that call, and later writes are
// mirrored where the original makes them.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"
#include "sh4ctx.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActionWeight = 0x0C0E25F4;     // ai_action_weight(ai, object) -> float
constexpr uint32_t kTestContact = 0x0C065E8C;      // ai_test_option_contact(player, record, s0, offset) + 2 words
constexpr uint32_t kTargetMove = 0x0C0661C8;       // ai_evaluate_target_move(player, record, s0, offset) + 2 words
constexpr uint32_t kTestFlags18 = 0x0C0E4C66;      // player_test_flags_0x18(player)
constexpr uint32_t kUpdateRolePose = 0x0C0E68E0;   // player_ai_update_role_pose(ai, mode)
constexpr uint32_t kActionAllowed = 0x0C061600;    // ai_action_allowed(slot, player, object, wanted)
constexpr uint32_t kSetReach = 0x0C0DAE38;         // player_set_value_4a4_clear_flag_100(player, value)
constexpr uint32_t kClearStateBlock = 0x0C0657DC;  // player_clear_state_block(block)
constexpr uint32_t kMarkContact = 0x0C062812;      // ai_mark_contact(slot, player, object)
constexpr uint32_t kClearFlag85 = 0x0C062890;      // player_clear_flag_0x85(slot)
constexpr uint32_t kTypeRangeFlag = 0x0C067F9C;    // ai_type_range_flag(player)

// Match context (r14).
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextBall = 20;            // record whose word +276 is a flag cleared by mode 7
constexpr uint32_t kContextObjects = 56;         // table of object records by object index
constexpr uint32_t kContextControllers = 84;     // controller record per team slot
constexpr uint32_t kWorldWord14496 = 14496;
constexpr uint32_t kBallFlag276 = 276;
constexpr uint32_t kControllerActive = 52, kControllerScale = 124;   // word, float

// Object record.
constexpr uint32_t kObjectClass = 16;            // byte: 20 takes the weight from the object (scaled)
constexpr uint32_t kObjectVariant = 17;          // byte
constexpr uint32_t kObjectSide = 19;             // signed byte
constexpr uint32_t kObjectKind = 24;             // byte: 1 contact test, 2 target move
constexpr uint32_t kObjectFlags = 25;            // byte: bit 5 goes into the candidate
constexpr uint32_t kObjectWeight = 88;           // float
constexpr uint8_t kObjectFlagCandidate = 0x20;

// The record passed by the caller: its half-word +4 is a default reach.
constexpr uint32_t kRecordReach = 4;

// Player record.
constexpr uint32_t kPlayerTeamSlot = 14;         // signed byte
constexpr uint32_t kPlayerFlags = 24;            // word: bit 1 mirrors the player, bit 8 see below
constexpr uint32_t kPlayerHeading = 44;          // word
constexpr uint32_t kPlayerDistance = 1184;       // float: distance covered along the action
constexpr uint32_t kPlayerLength = 1188;         // float
constexpr uint32_t kPlayerAi = 3328;             // word: AI record

// AI record.
constexpr uint32_t kAiLinked = 22;               // byte
constexpr uint32_t kAiMode = 24;                 // byte
constexpr uint32_t kAiHeading = 52;              // word
constexpr uint32_t kAiCode = 65;                 // byte
constexpr uint32_t kAiDefault84 = 84, kAiDefault88 = 88, kAiDefault92 = 92;   // words: the slot's +64 by mode
constexpr uint32_t kAiByte100 = 100;             // signed byte: 1 sets the slot's +87
constexpr uint32_t kAiState = 208;               // byte: 2, 3 or 4 for a pending target move
constexpr uint32_t kAiPointX = 524, kAiPointZ = 528;   // floats copied to the slot's +160/+164
constexpr uint32_t kAiWord552 = 552;
constexpr uint32_t kAiPoseLock = 556;            // byte
constexpr uint32_t kAiByte964 = 964;

// Slot record.
constexpr uint32_t kSlotEntry = 0;               // word: action entry (float +84 offset, float +96 reach)
constexpr uint32_t kSlotObject = 4;
constexpr uint32_t kSlotOffset = 20;             // word: the candidate's heading offset
constexpr uint32_t kSlotReachSet = 42;           // byte
constexpr uint32_t kSlotHeading = 56;            // word: player heading + offset, 16 bits
constexpr uint32_t kSlotAiHeading = 60;
constexpr uint32_t kSlotParameter = 64;          // word: chosen by the mode (stack argument 2)
constexpr uint32_t kSlotObjectIndex = 68;        // word: -1 once applied, the object index when refused
constexpr uint32_t kSlotWorldWord = 72, kSlotAiWord552 = 76;
constexpr uint32_t kSlotArgument0 = 80, kSlotAiCode = 81, kSlotArgument1 = 82, kSlotByte83 = 83;
constexpr uint32_t kSlotAiMode = 84, kSlotSide = 85, kSlotArgument2 = 86, kSlotByte87 = 87, kSlotParameterSet = 88;
constexpr uint32_t kSlotWord108 = 108;
constexpr uint32_t kSlotRequest = 112, kSlotSaveBlock = 114;   // bytes
constexpr uint32_t kSlotState = 117;             // byte: the result
constexpr uint32_t kSlotCode = 137;              // byte: 19 takes the reach from the entry
constexpr uint32_t kSlotPointA = 152, kSlotPointB = 156;   // floats
constexpr uint32_t kSlotTargetX = 160, kSlotTargetZ = 164;
constexpr uint32_t kSlotLateral = 180;           // word: signed lateral weight
constexpr uint32_t kSlotCurrentSide = 197;       // signed byte
constexpr uint32_t kSlotCandidate = 208;         // the 14-byte candidate
constexpr uint32_t kSlotBlock = 276;             // the 52-byte state block
constexpr uint32_t kSlotDirection = 284;         // three floats and a word
constexpr uint32_t kEntryOffset = 84, kEntryReach = 96;

// The candidate block (on the stack at +12, in the slot at +208).
struct Candidate {
    static constexpr uint32_t kValid = 0;        // byte: 1
    static constexpr uint32_t kIndex = 2;        // half-word: the object index
    static constexpr uint32_t kMode = 4;         // float: the action mode
    static constexpr uint32_t kWeight = 8;       // float
    static constexpr uint32_t kFlag = 12;        // byte: the object's flag bit 5
    static constexpr uint32_t kSide = 13;        // byte: the action word's side bit
};
constexpr uint32_t kFrameCandidate = 12;

constexpr uint8_t kStateUntested = 3;
constexpr uint8_t kStateApplied = 1;
constexpr uint8_t kAiStateTargetMove = 2;
constexpr int32_t kNoObject = -1;
constexpr float kDirectionDown = -1.0f;

}  // namespace

// ai_pipeline_apply_action: see the file comment. The four stack arguments are two bytes copied into the slot
// (+80, +82; the first also goes to the tests), the mode (+86, choosing the slot's +64) and the wanted kind for
// ai_action_allowed (non-zero runs the tests).
int32_t pipeline_apply_action(uint32_t slot, uint32_t player, uint32_t record, uint32_t action,
                              ContextPointer context) {
    const uint32_t argument0 = stack_argument(0), argument1 = stack_argument(1);
    const uint32_t mode = stack_argument<uint8_t>(2);
    const int32_t wanted = stack_argument<int32_t>(3);
    // r8-r13, fr15, pr and 28 bytes of locals (the candidate at +12).
    GuestFrame frame(60);
    const uint32_t ctx = context.address;
    const uint32_t candidate = frame[kFrameCandidate];
    const int32_t testArgument = static_cast<int8_t>(argument0);

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t object =
        load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * bitfield_extract_s16(action, kActionIndexField));
    uint8_t aiState = load<uint8_t>(ai + kAiState);
    store<uint8_t>(slot + kSlotState, kStateUntested);
    uint32_t offset = load<uint32_t>(load<uint32_t>(slot + kSlotEntry) + kEntryOffset);
    if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) offset = 0u - offset;

    // The candidate.
    const uint32_t index = bitfield_extract_s16(action, kActionIndexField);
    store<uint16_t>(candidate + Candidate::kIndex, static_cast<uint16_t>(index));
    const uint32_t actionMode = bitfield_extract_s16(action, kActionModeField) & 0xFFFF;
    store<float>(candidate + Candidate::kMode, static_cast<float>(static_cast<int32_t>(actionMode)));
    store<uint8_t>(candidate + Candidate::kSide, load<int8_t>(action) & 1);
    const bool flagged = (load<uint8_t>(object + kObjectFlags) & kObjectFlagCandidate) != 0;
    store<uint8_t>(candidate + Candidate::kFlag, flagged ? 1 : 0);
    store<uint8_t>(candidate + Candidate::kValid, 1);
    store<float>(slot + kSlotDirection + 8, 0.0f);
    store<float>(slot + kSlotDirection + 4, 0.0f);
    store<float>(slot + kSlotDirection, 0.0f);
    store<uint32_t>(slot + kSlotDirection + 12, 0);
    float weight;
    if (load<uint8_t>(object + kObjectClass) == 20) {
        const uint32_t controller = load<uint32_t>(ctx + kContextControllers +
                                                   4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)));
        weight = load<int32_t>(controller + kControllerActive) != 0
                     ? load<float>(object + kObjectWeight) * load<float>(controller + kControllerScale)
                     : load<float>(object + kObjectWeight);
    } else {
        weight = call_game<float>(kActionWeight, ai, object);
    }
    store<float>(candidate + Candidate::kWeight, weight);

    // The tests, for a wanted kind of at least 1.
    const auto test = [&](uint32_t address, uint32_t testOffset) {
        PushedWords pushed{slot + kSlotBlock, candidate};
        const int32_t state =
            call_game<int32_t>(address, player, record, static_cast<uint32_t>(testArgument), testOffset);
        store<uint8_t>(slot + kSlotState, static_cast<uint8_t>(state));
    };
    const auto target_move = [&]() {
        store<float>(slot + kSlotTargetX, load<float>(ai + kAiPointX));
        store<float>(slot + kSlotTargetZ, load<float>(ai + kAiPointZ));
        test(kTargetMove, offset & 0xFFFF);
        return load<uint8_t>(slot + kSlotState);
    };
    const auto pend_target_move = [&]() {
        store<uint8_t>(ai + kAiState, kAiStateTargetMove);
        aiState = kAiStateTargetMove;
        store<uint32_t>(slot + kSlotWord108, load<uint32_t>(ai + kAiWord552));
    };
    if (wanted >= 1) {
        const uint8_t kind = load<uint8_t>(object + kObjectKind);
        if (kind == 1) {
            test(kTestContact, offset);
        } else if (kind == 2) {
            const uint8_t state = load<uint8_t>(ai + kAiState);
            if (state == 4) {
                const uint8_t result = target_move();
                if (result == 4) {
                    pend_target_move();
                } else if (result > 1) {
                    store<uint8_t>(ai + kAiPoseLock, 0);
                    if (call_game<int32_t>(kTestFlags18, player) == 1 && load<int8_t>(slot + kSlotCandidate) == 0) {
                        if (((load<uint32_t>(player + kPlayerFlags) >> 8) & 1) == 0 ||
                            load<int32_t>(slot + kSlotObjectIndex) != kNoObject) {
                            call_game(kUpdateRolePose, ai, 1u);
                        }
                    }
                }
            } else if (state == 3) {
                const uint8_t result = target_move();
                if (result == 4 || result == 3 || (result > 1 && load<uint8_t>(object + kObjectVariant) == 26)) {
                    pend_target_move();
                }
            } else if (state == 2) {
                store<uint32_t>(slot + kSlotWord108, load<uint32_t>(ai + kAiWord552));
            }
        }
    }

    if (call_game<int32_t>(kActionAllowed, slot, player, object, static_cast<uint32_t>(wanted)) == 0) {
        store<uint32_t>(slot + kSlotObjectIndex, load<uint16_t>(candidate + Candidate::kIndex));
    } else {
        // Copy the candidate and the action's parameters into the slot.
        store<int32_t>(slot + kSlotOffset, static_cast<int16_t>(offset));
        store<uint8_t>(slot + kSlotCandidate + Candidate::kValid, load<uint8_t>(candidate + Candidate::kValid));
        store<uint16_t>(slot + kSlotCandidate + Candidate::kIndex, load<uint16_t>(candidate + Candidate::kIndex));
        store<float>(slot + kSlotCandidate + Candidate::kMode, load<float>(candidate + Candidate::kMode));
        store<float>(slot + kSlotCandidate + Candidate::kWeight, load<float>(candidate + Candidate::kWeight));
        store<uint8_t>(slot + kSlotCandidate + Candidate::kFlag, load<uint8_t>(candidate + Candidate::kFlag));
        store<uint8_t>(slot + kSlotCandidate + Candidate::kSide, load<uint8_t>(candidate + Candidate::kSide));
        store<uint32_t>(slot + kSlotObject, object);
        store<uint32_t>(slot + kSlotHeading,
                        (load<uint32_t>(slot + kSlotOffset) + load<uint32_t>(player + kPlayerHeading)) & 0xFFFF);
        store<uint8_t>(slot + kSlotArgument0, static_cast<uint8_t>(argument0));
        store<uint8_t>(slot + kSlotArgument1, static_cast<uint8_t>(argument1));
        store<uint8_t>(slot + kSlotAiCode, load<uint8_t>(ai + kAiCode));
        store<uint32_t>(slot + kSlotAiHeading, load<uint32_t>(ai + kAiHeading));
        store<uint8_t>(slot + kSlotAiMode, load<uint8_t>(ai + kAiMode));
        store<uint8_t>(slot + kSlotSide, load<uint8_t>(slot + kSlotCurrentSide));
        store<uint8_t>(slot + kSlotByte83, mode == 1 ? 1 : load<uint8_t>(ai + kAiByte964));
        store<uint32_t>(slot + kSlotWorldWord, load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldWord14496));
        store<uint32_t>(slot + kSlotAiWord552, load<uint32_t>(ai + kAiWord552));
        store<uint8_t>(slot + kSlotArgument2, static_cast<uint8_t>(mode));
        store<uint8_t>(slot + kSlotParameterSet, 0);
        if (mode == 12) {
            store<uint32_t>(slot + kSlotParameter, 0);
        } else if (mode == 6) {
            store<uint32_t>(slot + kSlotParameter, load<uint32_t>(ai + kAiDefault92));
        } else if (mode == 1) {
            const int32_t lateral = load<int32_t>(slot + kSlotLateral);
            const uint32_t size = lateral >= 0 ? static_cast<uint32_t>(lateral) : 0u - static_cast<uint32_t>(lateral);
            if ((size & 0xFFFF) == 0) {
                store<uint32_t>(slot + kSlotParameter, load<uint32_t>(ai + kAiDefault88));
            } else {
                store<uint32_t>(slot + kSlotParameter, load<uint32_t>(slot + kSlotLateral));
                store<uint8_t>(slot + kSlotParameterSet, 1);
            }
        } else {
            store<uint32_t>(slot + kSlotParameter, load<uint32_t>(ai + kAiDefault84));
        }

        // The reach: the entry's for code 19, else the record's default; a reach past the length is flagged.
        if (call_game<int32_t>(kTestFlags18, player) == 0) {
            const float reach = load<uint8_t>(slot + kSlotCode) == 19
                                    ? load<float>(load<uint32_t>(slot + kSlotEntry) + kEntryReach)
                                    : static_cast<float>(static_cast<int32_t>(load<uint16_t>(record + kRecordReach)));
            call_game(kSetReach, player, reach);
            const float entryWeight = call_game<float>(kActionWeight, ai, load<uint32_t>(slot + kSlotEntry));
            const float end = load<float>(player + kPlayerDistance) + entryWeight;
            if (!(load<float>(player + kPlayerLength) > end)) store<uint8_t>(slot + kSlotReachSet, 1);
        }

        // The state block: kept for a pending target move (and its direction set from the slot's points),
        // cleared otherwise.
        const uint8_t kind = load<uint8_t>(object + kObjectKind);
        const auto state_above_one = [&]() { return load<uint8_t>(slot + kSlotState) > 1; };
        bool keep = false, turn = false;
        if (!(wanted == 0 && state_above_one())) {
            if (kind == 1 && !state_above_one()) {
                keep = true;
            } else if (load<uint8_t>(object + kObjectKind) == 2) {
                if (aiState == 4 || aiState == 3) {
                    keep = true;
                } else if (load<uint8_t>(object + kObjectKind) == 2 && load<uint8_t>(ai + kAiState) == 2) {
                    keep = turn = true;
                }
            }
        }
        if (keep) {
            store<uint8_t>(slot + kSlotRequest, 1);
            store<uint8_t>(slot + kSlotSaveBlock, 1);
            if (turn) {
                const float pointB = load<float>(slot + kSlotPointB);
                const float pointA = load<float>(slot + kSlotPointA);
                // The original leaves both points in the first float argument registers.
                g_cpu.fr.f[4] = pointB;
                g_cpu.fr.f[5] = pointA;
                store<float>(slot + kSlotDirection, pointA);
                store<float>(slot + kSlotDirection + 4, pointB);
                store<float>(slot + kSlotDirection + 8, kDirectionDown);
                store<float>(slot + kSlotPointA, 0.0f);
                store<float>(slot + kSlotPointB, 0.0f);
            }
        } else {
            store<uint8_t>(slot + kSlotRequest, 0);
            call_game(kClearStateBlock, slot + kSlotBlock);
        }

        store<int32_t>(slot + kSlotObjectIndex, kNoObject);
        store<uint8_t>(slot + kSlotState, kStateApplied);
        const uint8_t currentSide = load<uint8_t>(slot + kSlotCurrentSide);
        if (currentSide == 1 || currentSide == 2 || currentSide == 3 || currentSide == 4) {
            if (load<int8_t>(object + kObjectSide) != load<int8_t>(slot + kSlotCurrentSide)) {
                const int8_t side = load<int8_t>(object + kObjectSide);
                store<int8_t>(slot + kSlotCurrentSide, side);
                store<int8_t>(slot + kSlotSide, side);
            }
        }
        call_game(kMarkContact, slot, player, object);
        if (load<int8_t>(ai + kAiByte100) == 1) store<uint8_t>(slot + kSlotByte87, 1);
        call_game(kClearFlag85, slot);
        if (load<uint8_t>(ai + kAiMode) == 3 || static_cast<int8_t>(argument0) != 0 ||
            load<uint8_t>(ai + kAiLinked) == 1) {
            if (!state_above_one() && call_game<int32_t>(kTypeRangeFlag, player) == 1) {
                call_game(kSetReach, player, load<float>(player + kPlayerDistance));
                store<uint8_t>(slot + kSlotReachSet, 1);
            }
        }
    }

    if (mode == 7) {
        const uint32_t ball = load<uint32_t>(ctx + kContextBall);
        if (load<int32_t>(ball + kBallFlag276) == 1 && load<uint8_t>(slot + kSlotState) > 1) {
            store<uint32_t>(load<uint32_t>(ctx + kContextBall) + kBallFlag276, 0);
        }
    }
    return load<int8_t>(slot + kSlotState);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C061078, ai_pipeline_apply_action, game::player::pipeline_apply_action)
