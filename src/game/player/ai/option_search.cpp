// The selector-driven action choice of the per-player AI dispatcher. The AI record's stage byte (+24) names a set of
// option tables (ai_select_action_blocks, later ai_pick_selector_table): a list of 12-byte option entries (a reach at
// +0 and an action code at +10) and a parallel list of 4-byte rows. Every option is prepared, gated, dispatched to its
// animation key and resolved into an action word; the action's object then has to reach the ball on the match
// track - the timing comes from the time left for the entry and the object's own timing - at a height within its
// row's tolerance and within the option's reach. The nearest such option is applied through the action pipeline.
// When nothing applies the routine retries with another stage (7, then 0 ends it), or gives up.
//
// Takes the AI slot record (`slot`) and the player record (`player`, AI record at +0xD00). Field meanings beyond
// what the tests show are not established; offsets are written out.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClassify = 0x0C05D1B2;          // ai_classify_by_type(slot, player): category in the low byte
constexpr uint32_t kFastBallCode = 0x0C05B7C2;      // ai_try_set_code7_ball_fast(slot, player, category) -> 0 stops
constexpr uint32_t kActionVariant = 0x0C05CEFA;     // ai_action_variant(slot, player) -> entry for this attempt
constexpr uint32_t kListGate = 0x0C0ADF18;          // ai_action_list_gate(ball, player, out) -> 1
constexpr uint32_t kPrepareAction = 0x0C062004;     // ai_pipeline_prepare_action(slot, player, out, mode)
constexpr uint32_t kActionVetoed = 0x0C0629B4;      // ai_action_vetoed(slot, player, prepared, mode) -> 0 vetoes
constexpr uint32_t kSelectBlocks = 0x0C05B8DA;      // ai_select_action_blocks(slot, player, entry, out) + 3 words
constexpr uint32_t kFirstOption = 0x0C05BB08;       // ai_option_code_by_distance_or_edge(slot, player, kind, category)
constexpr uint32_t kCandidateGate = 0x0C05BCD8;     // ai_candidate_gate_by_kind(slot, player, prepared, entry) + row
constexpr uint32_t kDispatchKind = 0x0C0ED614;      // anim_key_dispatch(slot, player, entry, 0) + kind pointer
constexpr uint32_t kTimeLeft = 0x0C0682A0;          // ai_time_left_for_entry(player, record, entry word, time)
constexpr uint32_t kResolveAction = 0x0C0616AE;     // ai_pipeline_resolve_action_word(slot, player, action, record)
constexpr uint32_t kRatioRoundUp = 0x0C109E6A;      // ratio_round_up(value, step): frames, rounded up
constexpr uint32_t kPassTarget = 0x0C05CAF4;        // ai_option_gate (tentatively the pass-target update) + 2 words
constexpr uint32_t kTrackSample = 0x0C071D50;       // match_track_sample_at(world, time, x out, y out) + z out
constexpr uint32_t kEntryTypeEligible = 0x0C06899A; // ai_entry_type_eligible(player, object) -> 1
constexpr uint32_t kClearStateFlags = 0x0C0F5824;   // player_clear_state_flags(kick record)
constexpr uint32_t kApplyAction = 0x0C061078;       // ai_pipeline_apply_action(slot, player, record, action) + 4 words
constexpr uint32_t kPickSelectorTable = 0x0C05D23A; // ai_pick_selector_table(player, category, selector out, list out)
constexpr uint32_t kResetActionSlot = 0x0C0F5790;   // player_reset_action_slot_state(kick record, player)

// Match context (r14).
constexpr uint32_t kContextWorld = 4, kContextMatch = 8, kContextKick = 16, kContextBall = 20;
constexpr uint32_t kContextObjects = 56, kContextTeams = 76, kContextControllers = 84;
constexpr uint32_t kWorldTrackHead = 4;         // word: newest slot of the match track ring
constexpr uint32_t kWorldTrack = 152;           // 512 track samples of 28 bytes (float height at +24)
constexpr uint32_t kTrackSampleSize = 28, kTrackSampleHeight = 24, kTrackMask = 511;
constexpr uint32_t kWorldBall = 14488;          // word: ball record (float +20 its speed)
constexpr uint32_t kWorldFlag14680 = 14680;     // signed byte
constexpr uint32_t kBallSpeed = 20;
constexpr uint32_t kMatchPlayer204 = 204;       // word: player number
constexpr uint32_t kKickSide = 16, kKickWord112 = 112, kKickRemaining = 68;
constexpr uint32_t kBallWord272 = 272;          // word of the ball record, cleared when the attempt ends
constexpr uint32_t kTeamPartner = 776;          // word: number of the team's partner player
constexpr uint32_t kControllerArmed = 156;      // byte of the controller record

// AI slot record.
constexpr uint32_t kSlotEntry = 0;              // word: entry (byte +16 a flag, +17 a kind, +19 a kind)
constexpr uint32_t kSlotSituation = 84;
constexpr uint32_t kSlotObjectIndex = 140;      // u16
constexpr uint32_t kSlotRequestedKind = 197;
constexpr uint32_t kSlotActionCode = 199;
constexpr uint32_t kSlotLinkedFlag = 208;

// Player record and its AI record.
constexpr uint32_t kPlayerNumber = 12, kPlayerControlled = 13, kPlayerTeamSlot = 14, kPlayerRow = 17;
constexpr uint32_t kPlayerObjectIndex = 68;     // signed half-word
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerActionTime = 1184, kPlayerTimeStep = 1192;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiByte23 = 23, kAiStage = 24, kAiWord28 = 28, kAiWord76 = 76, kAiByte208 = 208;
constexpr uint32_t kAiByte214 = 214, kAiByte556 = 556, kAiRow = 624;

// Action object records.
constexpr uint32_t kObjectId = 0, kObjectKind = 17, kObjectRowSelect = 25;
constexpr uint32_t kObjectRows = 48;            // 12-byte rows, float height at +4
constexpr uint32_t kObjectRowSize = 12, kObjectRowHeight = 4;
// The object's lead (+116), less the action word's mode or a bias (+92), over its step (+88) gives the frames from
// the action's start to its contact with the ball.
constexpr uint32_t kObjectStep = 88, kObjectLeadBias = 92, kObjectToleranceIndex = 100, kObjectLead = 116;
constexpr uint32_t kEntryKindByte19 = 19;

// Option entries of the selector tables.
constexpr uint32_t kOptionSize = 12, kOptionCode = 10;   // float reach at +0
constexpr uint32_t kRowSize = 4;

constexpr uint32_t kOptionCounts = 0x0C12B784;          // byte per selector: number of options
constexpr uint32_t kHeightTolerances = 0x0C192958;      // float per tolerance index of the object

constexpr float kFastBall = 0x1.BC71C4p+1f;             // game value 3.47222185
constexpr float kFarAway = 1000000.0f;
constexpr float kNoLead = -1.0f;
constexpr float kLowTolerance = 0x1.EB851Ap-4f;         // game value 0.119999982 (objects 336, 337)
constexpr float kHeaderTolerance = 0x1.FFFFFEp+0f;      // game value 1.99999988 (objects 278, 280)
constexpr float kDefaultTolerance = 0x1.999998p-2f;     // game value 0.399999976
constexpr float kEligibleExtra = 0x1.333332p-2f;        // game value 0.299999982
constexpr float kHeaderExtraReach = 3.0f;

constexpr uint8_t kNoOption = 0xFE;                     // -2 from ai_option_code_by_distance_or_edge
constexpr uint8_t kStageRetry = 7, kStageNone = 0;
constexpr uint8_t kSelectorSharedLead = 5;
constexpr uint8_t kApplied = 1, kAppliedKeepTrying = 4;

uint32_t widen(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

bool is_low_object(uint32_t id) { return id == 336 || id == 337; }
bool is_header_object(uint32_t id) { return id == 278 || id == 280; }

}  // namespace

// ai_select_and_run_action @0C05AC48 (see the file comment). Returns 1 when an action was applied (or the stage
// stays set for the next frame) and 0 otherwise; the slot's entry word, replaced by the action variant while the
// options are tried, is put back on those exits, and the ball record's word +272 is cleared on every exit.
//
// The apply step weighs some actions by whatever float its caller left in the first float argument register, so
// every value the original leaves there between calls is mirrored into it.
int32_t select_and_run_action(uint32_t slot, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    SavedCalleeSavedFloats savedFloats;
    SavedMacl savedMacl;
    GuestFrame frame(184);   // r8-r13, fr12-fr15, pr, macl and 136 bytes of locals
    const uint32_t kindByte = frame[4];      // stage handed to the animation key dispatch
    const uint32_t selectorByte = frame[8];  // option table selector
    const uint32_t optionCursor = frame[12]; // word: current 12-byte option entry
    const uint32_t passY = frame[28], passX = frame[60], passZ = frame[64];   // track point of a later option
    const uint32_t firstX = frame[76], firstY = frame[80], firstZ = frame[84];
    const uint32_t bestAction = frame[116];  // action word of the best option
    const uint32_t action = frame[120];      // action word being resolved
    const uint32_t blocks = frame[124];      // option list and row list chosen by ai_select_action_blocks
    const uint32_t prepared = frame[132];    // the prepared pair (two signed bytes)
    const auto set_float_argument = [](float value) { g_cpu.fr.f[4] = value; };

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<uint32_t>(frame[0], ai);
    const int8_t savedStage = load<int8_t>(ai + kAiStage);
    const int8_t savedRequest = load<int8_t>(slot + kSlotRequestedKind);
    const auto finish = [&](int32_t result) {
        store<uint32_t>(load<uint32_t>(ctx + kContextBall) + kBallWord272, 0);
        return result;
    };

    const uint8_t situation = load<uint8_t>(slot + kSlotSituation);
    if (!(situation == 0 || situation == 7 || situation == 1 || situation == 2 || situation == 3)) return finish(0);

    const uint32_t category = call_game<uint32_t>(kClassify, slot, player);
    const int8_t categoryByte = static_cast<int8_t>(category);
    if (call_game<uint32_t>(kFastBallCode, slot, player, category) == 0) return finish(0);

    const uint32_t savedEntry = load<uint32_t>(slot + kSlotEntry);
    int32_t stage = load<int8_t>(ai + kAiStage);
    store<uint32_t>(slot + kSlotEntry, call_game<uint32_t>(kActionVariant, slot, player));

    // The prepare mode: 7 when the team's partner may act on the action list (no prepare step then), 5 in stage 3,
    // 11 in stage 7 when the AI record's word +28 is 3, else 1.
    int8_t mode;
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * widen(load<int8_t>(player + kPlayerTeamSlot)));
    if (load<uint32_t>(team + kTeamPartner) == widen(load<int8_t>(player + kPlayerNumber)) &&
        call_game<int32_t>(kListGate, load<uint32_t>(ctx + kContextBall), player, prepared) == 1) {
        mode = 7;
    } else {
        const uint8_t stageByte = static_cast<uint8_t>(stage);
        if (stageByte == 3) mode = 5;
        else if (stageByte == 7 && load<int32_t>(ai + kAiWord28) == 3) mode = 11;
        else mode = 1;
        call_game(kPrepareAction, slot, player, prepared, widen(mode));
    }
    if (load<uint8_t>(slot + kSlotLinkedFlag) == 1 &&
        call_game<uint32_t>(kActionVetoed, slot, player, prepared, widen(mode)) == 0) {
        store<uint32_t>(slot + kSlotEntry, savedEntry);
        return finish(0);
    }

    uint8_t selector;
    {
        PushedWords blockArguments{widen(savedStage), static_cast<uint32_t>(stage), widen(categoryByte)};
        selector = static_cast<uint8_t>(call_game<uint32_t>(kSelectBlocks, slot, player, savedEntry, blocks));
    }
    store<uint8_t>(selectorByte, selector);
    if (selector == 0) return finish(0);
    store<uint32_t>(optionCursor, load<uint32_t>(blocks));
    uint32_t rowCursor = load<uint32_t>(blocks + 4);
    float timeLeft = 0.0f;

    const auto ball_speed = [&]() {
        return load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + kBallSpeed);
    };
    const auto prepare_if_requested = [&]() {
        if (load<uint8_t>(slot + kSlotRequestedKind) == 3) call_game(kPrepareAction, slot, player, prepared, widen(mode));
    };
    // The stage is the dispatch kind and the slot's requested kind while an option is tried, except that a retry
    // (stage 7) of category 2 dispatches kind 0.
    const auto request_stage_kind = [&]() {
        const uint8_t stageByte = static_cast<uint8_t>(stage);
        const uint8_t kind = (stageByte == kStageRetry && static_cast<uint8_t>(categoryByte) == 2) ? 0 : stageByte;
        store<uint8_t>(kindByte, kind);
        store<int8_t>(slot + kSlotRequestedKind, load<int8_t>(kindByte));
    };
    const auto action_object = [&]() {
        return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * action_index(action));
    };
    const auto action_mode = [&]() {
        return static_cast<float>(static_cast<int32_t>(bitfield_extract_s16(action, kActionModeField) & 0xFFFF));
    };
    const auto action_side = [&]() { return widen(load<int8_t>(action)) & 1; };
    // The object's row: chosen by the AI record when bit 0 of the object's byte +25 is set, else by the player.
    const auto row_height = [&](uint32_t object, uint8_t row) {
        return load<float>(object + kObjectRows + kObjectRowSize * row + kObjectRowHeight);
    };
    const auto row_of = [&](uint32_t object) {
        return (load<uint8_t>(object + kObjectRowSelect) & 1) == 1 ? load<uint8_t>(ai + kAiRow)
                                                                    : load<uint8_t>(player + kPlayerRow);
    };
    const auto frames = [&](float value, float step) {
        return call_game<uint32_t>(kRatioRoundUp, value, step);
    };
    const auto sample_track = [&](uint32_t time, uint32_t x, uint32_t y, uint32_t z) {
        PushedWords zOut{z};
        call_game(kTrackSample, load<uint32_t>(ctx + kContextWorld), time, x, y);
    };
    const auto squared_distance = [&](uint32_t x, uint32_t z) {
        const float dx = load<float>(x) - load<float>(player + kPlayerX);
        const float dz = load<float>(z) - load<float>(player + kPlayerZ);
        const float dzSquared = dz * dz;
        return dx * dx + dzSquared;
    };

    while (static_cast<uint8_t>(stage) != kStageNone) {
        uint8_t applied = 3;
        set_float_argument(kFarAway);
        float bestDistance = kFarAway;
        uint32_t bestRecord = 0;
        uint8_t bestCode = 0xFF;
        bool aboveRowMiss = false;

        // Selectors 3 to 5 are not searched while the AI record's byte +23 is 1 and its word +76 clear: a slow
        // ball ends the attempt, a fast one retries with the table ai_pick_selector_table gives.
        if (load<uint8_t>(ai + kAiByte23) == 1 && load<uint32_t>(ai + kAiWord76) == 0) {
            const uint8_t current = load<uint8_t>(selectorByte);
            if (current == 3 || current == 4 || current == 5) {
                if (kFastBall > ball_speed()) {
                    stage = kStageNone;
                    continue;
                }
                stage = kStageRetry;
                call_game(kPickSelectorTable, player, widen(categoryByte), selectorByte, optionCursor);
                continue;
            }
        }

        // The option ai_option_code_by_distance_or_edge prefers is tried first: it only needs to reach the ball's
        // track point within its row's tolerance and its own reach.
        store<uint8_t>(kindByte, static_cast<uint8_t>(stage));
        const int8_t firstOption = static_cast<int8_t>(call_game<uint32_t>(
            kFirstOption, slot, player, widen(load<int8_t>(kindByte)), widen(categoryByte)));
        const auto try_first_option = [&]() {
            if (static_cast<uint8_t>(firstOption) == kNoOption) return;
            const uint32_t entry = load<uint32_t>(optionCursor) + kOptionSize * widen(firstOption);
            store<int8_t>(slot + kSlotActionCode, load<int8_t>(entry + kOptionCode));
            const uint32_t row = rowCursor + kRowSize * widen(firstOption);
            request_stage_kind();
            prepare_if_requested();
            uint32_t gate;
            {
                PushedWords rowArgument{row};
                gate = call_game<uint32_t>(kCandidateGate, slot, player, prepared, entry);
            }
            if (gate == 0) {
                store<int8_t>(slot + kSlotRequestedKind, savedRequest);
                return;
            }
            uint32_t record, object, passTime, passes;
            {
                PushedWords kindPointer{kindByte};
                record = call_game<uint32_t>(kDispatchKind, slot, player, load<uint32_t>(slot + kSlotEntry), 0u);
                store<int8_t>(slot + kSlotRequestedKind, savedRequest);
                timeLeft = call_game<float>(kTimeLeft, player, record, load<uint32_t>(savedEntry),
                                            load<float>(player + kPlayerActionTime));
                PushedWords choice{widen(load<int8_t>(kindByte)), 0u, prepared};
                call_game(kResolveAction, slot, player, action, record);
                object = action_object();
                const uint32_t waitFrames = frames(timeLeft, load<float>(player + kPlayerTimeStep));
                uint32_t leadFrames;
                {
                    PushedWords savedWait{waitFrames};
                    leadFrames =
                        frames(load<float>(object + kObjectLead) - action_mode(), load<float>(object + kObjectStep));
                }
                passTime = leadFrames + waitFrames;
                PushedWords passArguments{passTime, widen(load<int8_t>(selectorByte))};
                passes = call_game<uint32_t>(kPassTarget, slot, player, object, action_side());
            }
            if (passes == 0) return;
            sample_track(passTime, firstX, firstY, firstZ);
            const uint32_t id = load<uint32_t>(object + kObjectId);
            const float tolerance = is_low_object(id) ? kLowTolerance
                                    : is_header_object(id) ? kHeaderTolerance : kDefaultTolerance;
            set_float_argument(tolerance);
            if (std::fabs(row_height(object, row_of(object)) - load<float>(firstY)) > tolerance) return;
            const float dx = load<float>(firstX) - load<float>(player + kPlayerX);
            set_float_argument(dx);
            const float reach = load<float>(entry);
            const float dz = load<float>(firstZ) - load<float>(player + kPlayerZ);
            const float dzSquared = dz * dz;
            if (dx * dx + dzSquared > reach) return;
            bestRecord = record;
            bestCode = load<uint8_t>(slot + kSlotActionCode);
            store<uint16_t>(bestAction, load<uint16_t>(action));
        };
        try_first_option();

        if (bestRecord == 0) {
            // The other options of the table compete on distance. With the shared-lead selector (5) each one aims
            // with the lead of the first option that came close enough (kNoLead until then).
            uint32_t leadSource = 0;
            float sharedLead = kNoLead;
            bool aboveRowSeen = false;
            const auto try_option = [&](int32_t option) {
                if (option == static_cast<int32_t>(firstOption)) return;
                const uint32_t entry = load<uint32_t>(optionCursor);
                store<int8_t>(slot + kSlotActionCode, load<int8_t>(entry + kOptionCode));
                request_stage_kind();
                prepare_if_requested();
                uint32_t gate;
                {
                    PushedWords rowArgument{rowCursor};
                    gate = call_game<uint32_t>(kCandidateGate, slot, player, prepared, load<uint32_t>(optionCursor));
                }
                if (gate == 0) {
                    store<int8_t>(slot + kSlotRequestedKind, savedRequest);
                    return;
                }
                uint32_t record;
                {
                    PushedWords kindPointer{kindByte};
                    record = call_game<uint32_t>(kDispatchKind, slot, player, load<uint32_t>(slot + kSlotEntry), 0u);
                    store<int8_t>(slot + kSlotRequestedKind, savedRequest);
                    PushedWords choice{widen(load<int8_t>(kindByte)), 0u, prepared};
                    call_game(kResolveAction, slot, player, action, record);
                }
                const uint32_t object = action_object();

                // The lead this option aims with: its own, or with the shared-lead selector the shared one when
                // the track point at the shared (or own) timing is not below the option's row.
                float optionLead;
                if (load<uint8_t>(selectorByte) == kSelectorSharedLead) {
                    const uint8_t row = row_of(object);
                    const bool noSharedLead = sharedLead == kNoLead;
                    const uint32_t waitFrames = frames(timeLeft, load<float>(player + kPlayerTimeStep));
                    uint32_t leadFrames;
                    {
                        PushedWords savedWait{waitFrames};
                        if (noSharedLead) {
                            leadFrames = frames(load<float>(object + kObjectLead) - action_mode(),
                                                load<float>(object + kObjectStep));
                        } else {
                            leadFrames = frames(sharedLead - load<float>(leadSource + kObjectLeadBias),
                                                load<float>(leadSource + kObjectStep));
                        }
                    }
                    sample_track(waitFrames + leadFrames, passX, passY, passZ);
                    if (row_height(object, row) > load<float>(passY) || sharedLead == kNoLead) {
                        optionLead = load<float>(object + kObjectLead);
                    } else {
                        optionLead = sharedLead;
                    }
                } else {
                    optionLead = load<float>(object + kObjectLead);
                }

                const uint32_t waitFrames = frames(timeLeft, load<float>(player + kPlayerTimeStep));
                uint32_t leadFrames;
                {
                    PushedWords savedWait{waitFrames};
                    leadFrames = frames(optionLead - action_mode(), load<float>(object + kObjectStep));
                }
                const uint32_t passTime = leadFrames + waitFrames;
                uint32_t passes;
                {
                    PushedWords passArguments{passTime, widen(load<int8_t>(selectorByte))};
                    passes = call_game<uint32_t>(kPassTarget, slot, player, object, action_side());
                }
                if (passes == 0) return;
                sample_track(passTime, passX, passY, passZ);
                const uint32_t world = load<uint32_t>(ctx + kContextWorld);
                const uint32_t trackSlot = (load<uint32_t>(world + kWorldTrackHead) + passTime) & kTrackMask;
                const float trackHeight =
                    load<float>(multiply_32(kTrackSampleSize, trackSlot) + world + kWorldTrack + kTrackSampleHeight);

                const uint32_t id = load<uint32_t>(object + kObjectId);
                float tolerance;
                if (is_low_object(id)) {
                    tolerance = kLowTolerance;
                } else if (is_header_object(id)) {
                    tolerance = kHeaderTolerance;
                } else if (call_game<int32_t>(kEntryTypeEligible, player, object) == 1) {
                    tolerance = load<float>(kHeightTolerances + 4 * load<uint32_t>(object + kObjectToleranceIndex)) +
                                kEligibleExtra;
                } else {
                    tolerance = load<float>(kHeightTolerances + 4 * load<uint32_t>(object + kObjectToleranceIndex));
                }
                set_float_argument(tolerance);
                const uint8_t row = row_of(object);
                const float passHeight = load<float>(passY);
                if (std::fabs(row_height(object, row) - passHeight) > tolerance) {
                    // Out of tolerance: a pass point above the row while the track sample's height is negative
                    // counts as an above-row miss; any other miss clears that mark.
                    if (passHeight > row_height(object, row) && 0.0f > trackHeight) {
                        aboveRowMiss = true;
                        aboveRowSeen = true;
                    } else if (aboveRowMiss) {
                        aboveRowMiss = false;
                    }
                    return;
                }
                const bool noSharedLead = sharedLead == kNoLead;
                const float distance = squared_distance(passX, passZ);
                set_float_argument(distance);
                if (noSharedLead) {
                    sharedLead = load<float>(object + kObjectLead);
                    leadSource = object;
                }
                float reach = load<float>(load<uint32_t>(optionCursor));
                if (is_header_object(id)) reach = reach + kHeaderExtraReach;
                if (distance > reach) return;
                if (distance > bestDistance) return;
                bestDistance = distance;
                bestRecord = record;
                bestCode = load<uint8_t>(slot + kSlotActionCode);
                store<uint16_t>(bestAction, load<uint16_t>(action));
            };
            for (int32_t option = 0; option < load<uint8_t>(kOptionCounts + load<uint8_t>(selectorByte)); ++option) {
                try_option(option);
                store<uint32_t>(optionCursor, load<uint32_t>(optionCursor) + kOptionSize);
                rowCursor += kRowSize;
            }

            // A shared-lead search in which no option came close (nor missed above its row), with the world's flag
            // +14680 set and this player on the kick's side, marks the AI record (+214) and clears the kick's state
            // flags - unless the entry's byte +19 is 3.
            const uint32_t kick = load<uint32_t>(ctx + kContextKick);
            if (load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldFlag14680) == 1 &&
                load<uint8_t>(selectorByte) == kSelectorSharedLead && !aboveRowSeen && sharedLead == kNoLead &&
                load<uint32_t>(kick + kKickSide) == widen(load<int8_t>(player + kPlayerNumber)) &&
                load<uint8_t>(savedEntry + kEntryKindByte19) != 3) {
                store<uint8_t>(ai + kAiByte214, 1);
                call_game(kClearStateFlags, load<uint32_t>(ctx + kContextKick));
            }
        }

        if (bestRecord != 0) {
            store<int8_t>(slot + kSlotActionCode, static_cast<int8_t>(bestCode));
            prepare_if_requested();
            PushedWords applyArguments{1u, widen(mode), widen(load<int8_t>(prepared + 1)), widen(load<int8_t>(prepared))};
            applied = static_cast<uint8_t>(call_game<uint32_t>(kApplyAction, slot, player, bestRecord, bestAction));
            if (applied == kApplied) break;
        }

        // Nothing applied: a retry, a slow ball, or a found option (or an above-row miss) that the apply step did
        // not answer with 4 ends the attempt; otherwise another table is tried.
        if (static_cast<uint8_t>(stage) == kStageRetry || kFastBall > ball_speed()) {
            stage = kStageNone;
            break;
        }
        if (applied != kAppliedKeepTrying && (bestRecord != 0 || aboveRowMiss)) {
            stage = kStageNone;
            break;
        }
        if (static_cast<uint8_t>(stage) == 3) call_game(kPrepareAction, slot, player, prepared, 1u);
        // An uncontrolled player whose entry has its flag +16 set arms his controller in stage 2 (and stops), else
        // disarms it and retries; any other player retries.
        if (load<int8_t>(player + kPlayerControlled) == 0 &&
            load<uint8_t>(load<uint32_t>(slot + kSlotEntry) + 16) == 1) {
            const uint32_t controller =
                load<uint32_t>(ctx + kContextControllers + 4 * widen(load<int8_t>(player + kPlayerTeamSlot)));
            if (static_cast<uint8_t>(stage) == 2) {
                store<uint8_t>(controller + kControllerArmed, 1);
                stage = kStageNone;
            } else {
                store<uint8_t>(controller + kControllerArmed, 0);
                stage = kStageRetry;
            }
        } else {
            stage = kStageRetry;
        }
        call_game(kPickSelectorTable, player, widen(categoryByte), selectorByte, optionCursor);
    }

    const auto restore_entry_and_finish = [&](int32_t result) {
        store<uint32_t>(slot + kSlotEntry, savedEntry);
        return finish(result);
    };
    if (static_cast<uint8_t>(stage) != kStageNone) {
        // An action was applied: its stage becomes the requested kind of the next state.
        store<uint8_t>(slot + kSlotRequestedKind, static_cast<uint8_t>(stage));
        store<uint8_t>(ai + kAiStage, static_cast<uint8_t>(stage));
        return restore_entry_and_finish(1);
    }

    store<int8_t>(slot + kSlotRequestedKind, savedRequest);
    store<int8_t>(ai + kAiStage, savedStage);
    switch (load<uint8_t>(ai + kAiStage)) {
    case 1: store<uint8_t>(slot + kSlotActionCode, 34); break;
    case 2: store<uint8_t>(slot + kSlotActionCode, 35); break;
    case 3:
        store<uint8_t>(slot + kSlotActionCode, 40);
        store<uint32_t>(load<uint32_t>(ctx + kContextKick) + kKickWord112, 1);
        break;
    default: store<uint8_t>(slot + kSlotActionCode, 0); break;
    }

    // In stage 3 with the kick's remaining time at zero, an entry of kind 1 whose linked object (slot word +140) is
    // of kind 17 clears the kick's state and resets the player's action slot.
    const uint8_t stageBefore = static_cast<uint8_t>(savedStage);
    const auto linked_object = [&]() {
        return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * load<uint16_t>(slot + kSlotObjectIndex));
    };
    const auto reset_finished_kick = [&](uint32_t linked) {
        if (stageBefore != 3) return;
        if (!(load<float>(load<uint32_t>(ctx + kContextKick) + kKickRemaining) == 0.0f)) return;
        if (load<uint8_t>(load<uint32_t>(slot + kSlotEntry) + kObjectKind) != 1) return;
        if (load<uint8_t>(linked + kObjectKind) != 17) return;
        call_game(kClearStateFlags, load<uint32_t>(ctx + kContextKick));
        call_game(kResetActionSlot, load<uint32_t>(ctx + kContextKick), player);
    };
    const uint8_t entryKind = load<uint8_t>(load<uint32_t>(slot + kSlotEntry) + kObjectKind);
    if (entryKind == 1 || entryKind == 26 || entryKind == 24 || entryKind == 23) {
        const uint32_t linked = linked_object();
        // The match's player 204 with the AI record's byte +556 set and byte +208 at 3 or 4 keeps the attempt
        // alive while the ball is fast.
        if (load<uint32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchPlayer204) ==
                widen(load<int8_t>(player + kPlayerNumber)) &&
            load<int8_t>(ai + kAiByte556) == 1 &&
            (load<uint8_t>(ai + kAiByte208) == 3 || load<uint8_t>(ai + kAiByte208) == 4) && ball_speed() > kFastBall) {
            return restore_entry_and_finish(1);
        }
        reset_finished_kick(linked);
    } else if (entryKind == 10) {
        constexpr int32_t kFirstObject = 401, kObjectCount = 12;
        const int32_t index = load<int16_t>(player + kPlayerObjectIndex);
        if (static_cast<uint32_t>(index - kFirstObject) < static_cast<uint32_t>(kObjectCount)) {
            reset_finished_kick(linked_object());
        }
    }
    return restore_entry_and_finish(0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05AC48, ai_select_and_run_action, game::player::select_and_run_action)
