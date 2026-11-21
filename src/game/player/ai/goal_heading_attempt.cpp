// The goal-heading action attempt of the per-player dispatcher: it prepares a candidate for the slot's requested
// kind (or mode 7 when the team's partner may act on the action list, 8 while the slot is ready, 11 for a kick the
// player takes), resolves it into an action word and, when the action's object, the heading tests (on goal,
// between the posts, within the window) and the vetoes allow it, applies it through the pipeline.
//
// Takes the AI slot record (`slot`) and the player record (`player`, AI record at +0xD00). Field meanings beyond
// what the tests show are not established; offsets are written out.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kListGate = 0x0C0ADF18;       // ai_action_list_gate(ball, player, out) -> 1
constexpr uint32_t kPrepareAction = 0x0C062004;  // ai_pipeline_prepare_action(slot, player, out, mode)
constexpr uint32_t kDispatchKind = 0x0C0ED614;   // anim_key_dispatch(slot, player, entry, 0) + kind pointer -> record
constexpr uint32_t kResolveAction = 0x0C0616AE;  // ai_pipeline_resolve_action_word(slot, player, action, record)
constexpr uint32_t kApplyAction = 0x0C061078;    // ai_pipeline_apply_action(slot, player, record, action) + 4 words
constexpr uint32_t kActionVetoed = 0x0C0629B4;   // ai_action_vetoed(slot, player, prepared, mode) -> 1 allows
constexpr uint32_t kHeadingOnGoal = 0x0C062F7A;  // ai_heading_on_goal(slot, player) -> 1
constexpr uint32_t kHeadingWindow = 0x0C062E94;  // ai_heading_window_check(slot, player) -> 1
constexpr uint32_t kBetweenPosts = 0x0C0630A0;   // ai_heading_between_posts(slot, player, heading) -> 1
constexpr uint32_t kZoneValueRel = 0x0C0E6E88;   // player_zone_value_rel(player, heading) -> zone value
constexpr uint32_t kTypeRangeFlag = 0x0C067F9C;  // ai_type_range_flag(player) -> 1
constexpr uint32_t kResetOnEntry = 0x0C070378;   // ai_reset_on_state_entry(slot, player, flag)

// Match context (r14).
constexpr uint32_t kContextWorld = 4, kContextMatch = 8, kContextKick = 16, kContextBall = 20;
constexpr uint32_t kContextObjects = 56, kContextTeams = 76, kContextControllers = 84;
constexpr uint32_t kWorldBall = 14488;       // word: ball record (float +20 its speed)
constexpr uint32_t kWorldFlag14680 = 14680;  // signed byte
constexpr uint32_t kWorldCurrent = 15496;    // word: record whose byte +17 is a kind
constexpr uint32_t kMatchPlayer = 60;        // word: player number
constexpr uint32_t kKickState = 0, kKickSide = 16, kKickRemaining = 68;
constexpr uint32_t kBallWord272 = 272;       // word of the ball record, cleared when the attempt ends
constexpr uint32_t kTeamPartner = 776;
constexpr uint32_t kControllerArmed = 156;   // byte of the controller record

// AI slot record.
constexpr uint32_t kSlotEntry = 0;           // word: entry (byte +17 a kind)
constexpr uint32_t kSlotLinked = 4;          // word: linked descriptor (word +0 id, bytes +16, +17, +19)
constexpr uint32_t kSlotReady = 49;          // signed byte
constexpr uint32_t kSlotHeading = 52;        // word
constexpr uint32_t kSlotRequest = 68;        // word: -1 for none
constexpr uint32_t kSlotZone = 80, kSlotFlag = 82;     // signed bytes compared with a prepared pair
constexpr uint32_t kSlotEnteredKind = 85;
constexpr uint32_t kSlotDelay = 117;         // byte
constexpr uint32_t kSlotByte118 = 118;
constexpr uint32_t kSlotLastCode = 137, kSlotCode = 138;
constexpr uint32_t kSlotRequestedKind = 197; // byte: kind of the next state, cleared once taken
constexpr uint32_t kSlotByte200 = 200;
constexpr uint32_t kSlotLinkedFlag = 208;
constexpr uint32_t kSlotLinkedIndex = 210;   // u16: object index of the linked action

// Player record and its AI record.
constexpr uint32_t kPlayerNumber = 12, kPlayerControlled = 13, kPlayerTeamSlot = 14;
constexpr uint32_t kPlayerFlags = 24;        // word: bit 8 restricts the repeated action, bit 1 mirrors
constexpr uint32_t kPlayerHeading = 44;
constexpr uint32_t kPlayerObjectIndex = 68;  // signed half-word
constexpr uint32_t kPlayerActionTime = 1180; // float
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiByte21 = 21, kAiKind = 24, kAiZone = 64, kAiCount = 72, kAiPairCheck = 100;

// Object records.
constexpr uint32_t kObjectId = 0, kObjectKind = 17, kObjectByte19 = 19, kObjectByte24 = 24;
constexpr uint32_t kRecordTime = 4;          // u16 of the dispatched record

constexpr float kFastBall = 0x1.BC71C4p+1f;  // game value 3.47222185
constexpr uint8_t kModeList = 7, kModeReady = 8, kModeKind = 1, kModeKick = 11, kModeNone = 0;

bool kick_for(uint32_t player, uint32_t ctx) {
    const uint32_t kick = load<uint32_t>(ctx + kContextKick);
    const uint32_t number = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    return load<int32_t>(kick + kKickState) == 1 && load<uint32_t>(kick + kKickSide) == number;
}

bool kick_codes(uint32_t slot) {
    return (load<uint8_t>(slot + kSlotByte200) == 11 && load<uint8_t>(slot + kSlotCode) == 1) ||
           load<uint8_t>(slot + kSlotByte118) == 11;
}

}  // namespace

// ai_attempt_goal_heading_action @0C05F1F6 (see the file comment). At the end the ball record's word +272 is
// cleared and, for a player not under control, his controller is armed when the action's object has byte +19 == 2
// and the apply step returned 4.
void attempt_goal_heading_action(uint32_t slot, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(68);   // r8-r13, pr and 40 bytes of locals
    const uint32_t kindByte = frame[4];       // kind handed to the dispatch
    const uint32_t second = frame[28];        // a second prepared pair
    const uint32_t prepared = frame[32];      // the prepared pair: zone value and flag
    const uint32_t action = frame[36];        // the action word
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    uint8_t applied = 2;
    uint32_t object = 0;
    uint32_t record = 0;
    uint8_t mode = kModeNone;

    const auto dispatch_and_resolve = [&]() {
        PushedWords kindPointer{kindByte};
        record = call_game<uint32_t>(kDispatchKind, slot, player, load<uint32_t>(slot + kSlotEntry), 0u);
        PushedWords choice{static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kindByte))), 0u, prepared};
        call_game(kResolveAction, slot, player, action, record);
    };
    const auto object_of_action = [&]() {
        return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * action_index(action));
    };
    const auto apply = [&]() {
        PushedWords words{1u, static_cast<uint32_t>(mode),
                          static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(prepared + 1))),
                          static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(prepared)))};
        applied = call_game<uint8_t>(kApplyAction, slot, player, record, action);
    };
    const auto reset = [&]() { call_game(kResetOnEntry, slot, player, 0u); };

    do {   // leaving the loop runs the closing steps
        const uint8_t requested = load<uint8_t>(slot + kSlotRequestedKind);
        if (requested == 0) {
            if (load<uint8_t>(slot + kSlotEnteredKind) == 4) break;
        } else if (requested != 1 && requested != 2 && requested != 3) {
            break;
        }

        const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
        const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSlot));
        const bool partner = load<uint32_t>(team + kTeamPartner) ==
                             static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
        if (partner && call_game<int32_t>(kListGate, load<uint32_t>(ctx + kContextBall), player, prepared) == 1) {
            mode = kModeList;
        } else {
            if (load<int8_t>(slot + kSlotReady) == 1) mode = kModeReady;
            else if (load<int8_t>(slot + kSlotRequestedKind) != 0) mode = kModeKind;
            else if (kick_for(player, ctx) && kick_codes(slot)) mode = kModeKick;
            else mode = kModeNone;
            call_game(kPrepareAction, slot, player, prepared, static_cast<uint32_t>(mode));
        }

        // A pair check: the slot's zone and flag already equal the candidate for kind 1.
        if (load<int8_t>(ai + kAiPairCheck) == 1 &&
            (load<int8_t>(slot + kSlotLinkedFlag) == 0 ||
             load<int8_t>(slot + kSlotEnteredKind) == load<int8_t>(slot + kSlotRequestedKind))) {
            call_game(kPrepareAction, slot, player, second, 1u);
            if (load<int8_t>(slot + kSlotZone) == load<int8_t>(second) &&
                load<int8_t>(slot + kSlotFlag) == load<int8_t>(second + 1)) {
                break;
            }
        }
        if (load<int8_t>(ai + kAiByte21) == 0 && load<int8_t>(ai + kAiZone) == 0 && load<int32_t>(ai + kAiCount) < 6) {
            break;
        }

        store<int8_t>(kindByte, load<int8_t>(slot + kSlotRequestedKind));
        dispatch_and_resolve();
        object = object_of_action();

        if (kick_for(player, ctx)) {
            // Taking a kick: the candidate is redirected when the object's heading test passes or kick codes are
            // set, and dropped for some object kinds unless their heading tests pass.
            const int32_t id = load<int32_t>(object + kObjectId);
            const uint8_t objectKind = load<uint8_t>(object + kObjectKind);
            const uint8_t currentKind =
                load<uint8_t>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldCurrent) + kObjectKind);
            bool redirect = (id == 65 || id == 63 || id == 64) && call_game<int32_t>(kHeadingOnGoal, slot, player) == 1;
            if (!redirect && load<uint8_t>(object + kObjectKind) == 7) {
                redirect = call_game<int32_t>(kHeadingWindow, slot, player) == 1;
            }
            if (!redirect) redirect = kick_codes(slot);

            bool again = false;
            if (redirect) {
                const uint8_t lastCode = load<uint8_t>(slot + kSlotLastCode);
                if (lastCode == 2 || lastCode == 4) {
                    const uint32_t heading = load<uint32_t>(slot + kSlotHeading);
                    store<int8_t>(prepared, call_game<int8_t>(kZoneValueRel, player, heading));
                    store<int8_t>(prepared + 1, 0);
                    again = true;
                }
            } else if ((objectKind == 8 || objectKind == 14) && (currentKind == 17 || currentKind == 9)) {
                store<int8_t>(prepared, 0);
                store<int8_t>(prepared + 1, 0);
                again = true;
            } else {
                bool clear = false;
                bool decided = false;
                if (load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldFlag14680) == 0 && objectKind == 28 &&
                    call_game<int32_t>(kBetweenPosts, slot, player, load<uint32_t>(player + kPlayerHeading)) == 0) {
                    clear = decided = true;
                }
                if (!decided && (id == 177 || id == 178) && call_game<int32_t>(kHeadingOnGoal, slot, player) == 0) {
                    clear = decided = true;
                }
                if (!decided && objectKind == 27 && call_game<int32_t>(kHeadingWindow, slot, player) == 0) {
                    clear = true;
                }
                if (clear && load<int8_t>(prepared) != 0) {
                    store<int8_t>(kindByte, 0);
                    store<int8_t>(slot + kSlotRequestedKind, 0);
                    again = true;
                }
            }
            if (again) {
                dispatch_and_resolve();
                object = object_of_action();
            }
        }

        // The same action again: only with a matching time, and never against the player's restriction.
        if (action_index(action) == static_cast<uint32_t>(load<int16_t>(player + kPlayerObjectIndex))) {
            const uint32_t flags = load<uint32_t>(player + kPlayerFlags);
            if (((flags >> 8) & 1) != 0) {
                if (load<uint8_t>(load<uint32_t>(slot + kSlotEntry) + kObjectKind) != 26) break;
                if ((static_cast<uint32_t>(load<int8_t>(action)) & 1) == ((flags >> 1) & 1)) break;
            }
            const float time = static_cast<float>(static_cast<int32_t>(load<uint16_t>(record + kRecordTime)));
            if (!(time == load<float>(player + kPlayerActionTime))) break;
        }
        if (call_game<int32_t>(kTypeRangeFlag, player) != 0 && load<uint8_t>(slot + kSlotCode) != 1) {
            const uint8_t kind = load<uint8_t>(object_of_action() + kObjectKind);
            if (kind == 1 || kind == 26 || kind == 24) break;
        }

        if (load<int8_t>(slot + kSlotLinkedFlag) == 0) {
            const bool fastBall =
                call_game<int32_t>(kTypeRangeFlag, player) == 1 && load<uint8_t>(object + kObjectByte24) == 1 &&
                load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + 20) > kFastBall;
            if (!fastBall) {
                const bool waitingKick =
                    load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPlayer) !=
                        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber))) &&
                    load<uint8_t>(object + kObjectByte19) == 3 &&
                    load<float>(load<uint32_t>(ctx + kContextKick) + kKickRemaining) == 0.0f;
                if (!waitingKick) {
                    bool follow = load<uint8_t>(object + kObjectKind) == 1;
                    if (!follow) {
                        apply();
                        follow = applied > 1;
                    }
                    if (follow && load<int8_t>(player + kPlayerControlled) != 0 &&
                        load<int32_t>(slot + kSlotRequest) != -1 && load<int8_t>(slot + kSlotRequestedKind) != 0) {
                        const uint8_t delay = load<uint8_t>(slot + kSlotDelay);
                        if (delay == 4 || delay == 3 || delay == 5) store<int8_t>(slot + kSlotRequestedKind, 0);
                    }
                }
            }
        } else {
            // A linked action in use: a different action is applied when the vetoes allow it, depending on the AI
            // record's kind; some linked ids reset the state instead.
            if (static_cast<uint32_t>(load<uint16_t>(slot + kSlotLinkedIndex)) == action_index(action)) {
                // Same action as the linked one: nothing to apply.
            } else if (call_game<int32_t>(kActionVetoed, slot, player, prepared, static_cast<uint32_t>(mode)) == 1) {
                const uint8_t aiKind = load<uint8_t>(ai + kAiKind);
                if (aiKind == 1 || aiKind == 2) {
                    const int32_t linkedId = load<int32_t>(load<uint32_t>(slot + kSlotLinked));
                    if (linkedId == 63 || linkedId == 64 || linkedId == 61 || linkedId == 62) {
                        reset();
                        break;
                    }
                } else if (aiKind != 0) {
                    const uint32_t linked = load<uint32_t>(slot + kSlotLinked);
                    if (load<uint8_t>(linked + 16) == 4 && load<int32_t>(linked) != 397 &&
                        load<int8_t>(ai + kAiKind) != 0) {
                        reset();
                        break;
                    }
                }
                apply();
            }
        }

        if (mode == kModeList && applied > 1) {
            if (load<int8_t>(slot + kSlotLinkedFlag) != 0 &&
                load<uint8_t>(load<uint32_t>(slot + kSlotLinked) + kObjectKind) == 25) {
                store<int8_t>(slot + kSlotRequestedKind, 0);
                break;
            }
            if (load<uint8_t>(slot + kSlotLinkedFlag) == 1) {
                call_game(kPrepareAction, slot, player, prepared, static_cast<uint32_t>(kModeReady));
                if (load<int8_t>(prepared) != load<int8_t>(slot + kSlotZone) ||
                    load<int8_t>(load<uint32_t>(slot + kSlotLinked) + kObjectByte19) != 0) {
                    reset();
                }
            }
            store<uint8_t>(slot + kSlotReady, 1);
            store<int8_t>(slot + kSlotRequestedKind, 0);
        }
    } while (false);

    store<int32_t>(load<uint32_t>(ctx + kContextBall) + kBallWord272, 0);
    if (load<int8_t>(player + kPlayerControlled) != 0) return;
    const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
    const uint32_t controller = load<uint32_t>(ctx + kContextControllers + 4 * static_cast<uint32_t>(teamSlot));
    const bool arm = object != 0 && load<uint8_t>(object + kObjectByte19) == 2 && applied == 4;
    store<uint8_t>(controller + kControllerArmed, arm ? 1 : 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05F1F6, ai_attempt_goal_heading_action, game::player::attempt_goal_heading_action)
