// The per-frame refresh of an AI state record: before the player's decisions run, the record's view of the play is
// brought up to date - the frames left in the current action, distances and headings to the tracked points, a few
// latches, and the previous values of the fields that keep one.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTrackPos = 0x0C071DB2;         // match_track_pos(world, index, out x, out z)
constexpr uint32_t kFacingLatch = 0x0C0E65C4;      // player_update_facing_latch(record)
constexpr uint32_t kSampleFieldZones = 0x0C0E6524;  // player_sample_field_zones(record)
constexpr uint32_t kTangent = 0x0C027970;          // math_tan_u16(angle) -> float
constexpr uint32_t kPairMetrics = 0x0C0E8440;      // player_ai_check_pair_metrics(record)

// Fields of the player.
constexpr uint32_t kPlayerSlot = 12;           // s8
constexpr uint32_t kPlayerOtherTeam = 15;      // s8: index into MatchContext::team
constexpr uint32_t kPlayerFlags = 28;          // word; bit 0x2000 counts as "held"
constexpr uint32_t kPlayerActionIndex = 68;    // s16: index into MatchContext::object_array
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerActionClock = 1184;  // float: position along the current action
constexpr uint32_t kPlayerActionTarget = 1188;  // float: the position the action runs to
constexpr uint32_t kPlayerActionRate = 1192;   // float: frames of the action per frame
constexpr uint32_t kPlayerParts = 1920;        // 64-byte part records; x at +48, z at +56
constexpr uint32_t kPartSize = 64, kPartX = 48, kPartZ = 56;
constexpr uint32_t kPlayerOwner = 3328;        // pointer of a player: its AI state record

// Fields of the AI state record.
constexpr uint32_t kStatePlayer = 0;           // pointer to the player
constexpr uint32_t kStateIndex = 4;            // word: the player's index
constexpr uint32_t kStateOwnTeam = 12;         // s8: index into MatchContext::team
constexpr uint32_t kStateTeamCode = 52;        // word, compared as a halfword
constexpr uint32_t kStateFlag65 = 65;         // s8
constexpr uint32_t kStateCounter = 76;         // word
constexpr uint32_t kStateSideLatch = 104;         // u8 latch
constexpr uint32_t kStateFlag105 = 105;        // u8, cleared
constexpr uint32_t kStateAligned = 116;        // u8 latch
constexpr uint32_t kStateFlag122 = 122, kStateFlag123 = 123;  // u8, cleared
constexpr uint32_t kStateTrackedHeading = 132;    // u16 in a word: heading to the tracked point
constexpr uint32_t kStatePrevTrackedHeading = 136;  // word: its previous value
constexpr uint32_t kStatePartHeading = 140;    // u16 in a word
constexpr uint32_t kStateAimHeading = 144;     // u16 in a word: heading to the aim point
constexpr uint32_t kStateTrackedDistance = 148;   // float
constexpr uint32_t kStatePrevTrackedDistance = 152;  // float: its previous value
constexpr uint32_t kStateAimDistance = 156;    // float
constexpr uint32_t kStateWorldDistance = 160;  // float: to the world's point at +14684/+14688
constexpr uint32_t kStateMarkDistance = 164;   // float: to the match state's point at +236/+240
constexpr uint32_t kStatePairCode = 168;       // s8, reset to 9 with its previous value in +169
constexpr uint32_t kStatePrevPairCode = 169;
constexpr uint32_t kStatePairValue = 172;      // word, reset to -1
constexpr uint32_t kStateHeldFrames = 188, kStateFreeFrames = 192, kStateHeldCount = 196;  // words
constexpr uint32_t kStateLatch208 = 208, kStatePrevLatch208 = 209;  // s8 and its previous value
constexpr uint32_t kStateFlag213 = 213;        // u8, cleared
constexpr uint32_t kStateWantsTarget = 214;    // s8
constexpr uint32_t kStateTargetLatch = 215;    // u8
constexpr uint32_t kStateTargetOutranks = 217;  // u8: set by the target test below (meaning not established)
constexpr uint32_t kStateTarget = 220;         // word: player index, -2 = none
constexpr uint32_t kStateNextTarget = 224;     // word, consumed into +220 and reset to -2
constexpr uint32_t kStateActionCode = 230;     // s8: the current action's byte +18
constexpr uint32_t kStateFramesLeft = 232;     // u16: frames left in the current action, plus one
constexpr uint32_t kStateUseOwnPoints = 236;   // u8: 1 takes the points at +880/+888 instead of the world's
constexpr uint32_t kStateFlag237 = 237;        // u8, cleared
constexpr uint32_t kStateFlag184 = 184, kStateFlag229 = 229;  // u8, cleared
constexpr uint32_t kStatePointA = 524, kStatePrevPointA = 532;  // two floats each
constexpr uint32_t kStateLatch556 = 556, kStatePrevLatch556 = 557;
constexpr uint32_t kStatePartSelect = 757;     // s8: 0 takes part 21, else part 20
constexpr uint32_t kStateMode = 766;           // u8
constexpr uint32_t kStateOwnAimX = 880, kStateOwnAimZ = 888;

// Fields of other records.
constexpr uint32_t kTeamActiveSlot = 776;      // word
constexpr uint32_t kTeamModeAhead = 60, kTeamModeBehind = 61;  // s8, chosen by the sign of an x
constexpr uint32_t kActionCodeByte = 18;       // s8 of an action record
constexpr uint32_t kOwnerActionRecord = 628;   // pointer of an AI state record: its action record (byte +18)
constexpr uint32_t kWorldReference = 14488;    // pointer: the reference record (x +8, z +16, s16 +6, float +20)
constexpr uint32_t kWorldFlag = 14680;         // s8
constexpr uint32_t kWorldPointX = 14684, kWorldPointZ = 14688;
constexpr uint32_t kWorldAimX = 14692, kWorldAimZ = 14696;
constexpr uint32_t kMatchStateIndex204 = 204;   // word: a player index
constexpr uint32_t kMatchStateMarkX = 236, kMatchStateMarkZ = 240;
constexpr uint32_t kContextIndexRecord = 16;   // pointer: word +0 and word +16 (a player index)
constexpr uint32_t kContextPlayRecord = 20;    // pointer: s8 +126 (a player index, -2 none), word +160,
                                               // s16 +220, u8 +288 (a step 0 -> 1 -> 2)
constexpr uint32_t kContextPhaseRecord = 52;   // pointer: s16 +16, the phase

}  // namespace

// ai_state_frame_refresh @0C0E5F60: the per-frame refresh of AI state record `record` (see the file comment).
void ai_state_frame_refresh(uint32_t record, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 68;  // five registers, fr13..fr15, pr and 32 bytes of locals
    constexpr uint32_t kLocalZ = 0, kLocalX = 4;
    constexpr int32_t kNone = -2;
    constexpr uint32_t kHeldFlag = 0x2000;
    constexpr uint8_t kModeTracked = 1, kModeTrackedB = 24, kModeTrackedC = 26, kModePartHeading = 6;
    constexpr uint8_t kPairCodeOutside = 9, kPairCodeReset = 9;
    constexpr uint8_t kActionCode7 = 7;
    constexpr uint8_t kStepFirst = 0, kStepSecond = 1;
    constexpr int32_t kStepCounterMin = 12;
    constexpr int16_t kPhaseA = 2, kPhaseB = 7;
    constexpr int8_t kSideModeLatched = 3;
    constexpr int32_t kPartA = 20, kPartB = 21;
    constexpr int32_t kTrackAhead = 1;
    const float kCoincidentSquared = float_from_bits(0x33D6BF94);  // 1e-7
    constexpr float kMinReferenceHeight = 0x1.199998p+0f;  // 1.1 (0x3F8CCCCC)
    constexpr float kAlignedSlope = 0.35f;

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t player = load<uint32_t>(record + kStatePlayer);
    const uint32_t ownTeam = ctx.team(load<int8_t>(record + kStateOwnTeam));
    const uint32_t action =
        load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerActionIndex)));

    // Copies of a field into its "previous" twin, word or float alike, bit for bit.
    const auto copy_word = [&](uint32_t to, uint32_t from) {
        store<uint32_t>(record + to, load<uint32_t>(record + from));
    };
    const auto copy_byte = [&](uint32_t to, uint32_t from) { store<int8_t>(record + to, load<int8_t>(record + from)); };
    // Distance from the player to (x, z), the square root skipped below the game's epsilon.
    const auto distance_to = [&](float x, float z) {
        const float dx = load<float>(player + kPlayerX) - x;
        const float dz = load<float>(player + kPlayerZ) - z;
        const float dzSquared = dz * dz;
        const float squared = dx * dx + dzSquared;
        return kCoincidentSquared > squared ? 0.0f : std::sqrt(squared);
    };
    // Heading from the player to (x, z), through the context's direction routine.
    const auto heading_to = [&](float x, float z) {
        const float dz = z - load<float>(player + kPlayerZ);
        const uint32_t routine = load<uint32_t>(context.address);
        const float dx = x - load<float>(player + kPlayerX);
        return static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
    };

    const float actionLeft = load<float>(player + kPlayerActionTarget) - load<float>(player + kPlayerActionClock);
    store<uint8_t>(record + kStateFlag122, 0);
    store<uint8_t>(record + kStateFlag123, 0);
    const float framesLeft = actionLeft / load<float>(player + kPlayerActionRate) + 1.0f;
    copy_word(kStatePrevPointA, kStatePointA);
    copy_word(kStatePrevPointA + 4, kStatePointA + 4);
    copy_byte(kStatePrevLatch208, kStateLatch208);
    copy_byte(kStatePrevLatch556, kStateLatch556);
    store<uint16_t>(record + kStateFramesLeft, static_cast<uint16_t>(op_ftrc(framesLeft)));
    store<uint8_t>(record + kStateFlag105, 0);
    copy_word(kStatePrevTrackedDistance, kStateTrackedDistance);
    copy_word(kStatePrevTrackedHeading, kStateTrackedHeading);

    // The tracked point: the world's reference point, or the event track one entry ahead.
    const bool ownPoints = load<uint8_t>(record + kStateUseOwnPoints) == 1;
    if (ownPoints) {
        store<float>(frame[kLocalX], load<float>(load<uint32_t>(ctx.world() + kWorldReference) + 8));
        store<float>(frame[kLocalZ], load<float>(load<uint32_t>(ctx.world() + kWorldReference) + 16));
    } else {
        call_game<void>(kTrackPos, ctx.world(), kTrackAhead, frame[kLocalX], frame[kLocalZ]);
    }
    store<float>(record + kStateTrackedDistance, distance_to(load<float>(frame[kLocalX]), load<float>(frame[kLocalZ])));
    store<uint32_t>(record + kStateTrackedHeading,
                    heading_to(load<float>(frame[kLocalX]), load<float>(frame[kLocalZ])));

    // The aim point.
    if (load<uint8_t>(record + kStateUseOwnPoints) == 1) {
        store<float>(frame[kLocalX], load<float>(record + kStateOwnAimX));
        store<float>(frame[kLocalZ], load<float>(record + kStateOwnAimZ));
    } else {
        store<float>(frame[kLocalX], load<float>(ctx.world() + kWorldAimX));
        store<float>(frame[kLocalZ], load<float>(ctx.world() + kWorldAimZ));
    }
    store<float>(record + kStateAimDistance, distance_to(load<float>(frame[kLocalX]), load<float>(frame[kLocalZ])));
    store<uint32_t>(record + kStateAimHeading, heading_to(load<float>(frame[kLocalX]), load<float>(frame[kLocalZ])));

    const uint32_t world = ctx.world();
    store<float>(record + kStateWorldDistance,
                 distance_to(load<float>(world + kWorldPointX), load<float>(world + kWorldPointZ)));
    const uint32_t matchState = ctx.state();
    store<float>(record + kStateMarkDistance,
                 distance_to(load<float>(matchState + kMatchStateMarkX), load<float>(matchState + kMatchStateMarkZ)));

    // The target latch follows the record's wish only in the tracking modes.
    const uint8_t mode = load<uint8_t>(record + kStateMode);
    const bool tracking = mode == kModeTracked || mode == kModeTrackedB || mode == kModeTrackedC;
    store<uint8_t>(record + kStateTargetLatch, tracking && load<int8_t>(record + kStateWantsTarget) == 1 ? 1 : 0);

    // The next target becomes the target; with the world's flag set, the active player of the team without one
    // takes the other team's active slot, and the target "outranks" the record when its pair code is not 9, not
    // above this record's (compared unsigned) and its action code is 7.
    store<uint8_t>(record + kStateTargetOutranks, 0);
    copy_word(kStateTarget, kStateNextTarget);
    if (load<int8_t>(ctx.world() + kWorldFlag) == 1) {
        bool checkTarget = true;
        if (load<int32_t>(record + kStateTarget) == kNone) {
            if (load<int32_t>(ownTeam + kTeamActiveSlot) != load<int8_t>(player + kPlayerSlot)) {
                checkTarget = false;
            } else if (load<int32_t>(record + kStateTarget) == kNone) {
                const uint32_t otherTeam = ctx.team(load<int8_t>(player + kPlayerOtherTeam));
                store<uint32_t>(record + kStateTarget, load<uint32_t>(otherTeam + kTeamActiveSlot));
            }
        }
        if (checkTarget) {
            const uint32_t target = load<uint32_t>(ctx.player(load<int32_t>(record + kStateTarget)) + kPlayerOwner);
            const auto pair_code = [](uint32_t r) {
                return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(r + kStatePrevPairCode)));
            };
            if (load<uint8_t>(target + kStatePrevPairCode) != kPairCodeOutside &&
                !(pair_code(target) > pair_code(record)) &&
                load<uint8_t>(load<uint32_t>(target + kOwnerActionRecord) + kActionCodeByte) == kActionCode7) {
                store<uint8_t>(record + kStateTargetOutranks, 1);
            }
        }
    }
    store<int32_t>(record + kStateNextTarget, kNone);

    call_game<void>(kFacingLatch, record);

    // The step byte of the play record advances while the match state's +204 names this record's player.
    if (load<uint32_t>(ctx.state() + kMatchStateIndex204) == load<uint32_t>(record + kStateIndex)) {
        const auto play = [&] { return load<uint32_t>(context.address + kContextPlayRecord); };
        constexpr uint32_t kPlayStep = 288, kPlayCounter = 160, kPlayTeamCode = 220;
        const uint8_t step = load<uint8_t>(play() + kPlayStep);
        if (step == kStepFirst) {
            if (load<int8_t>(record + kStateFlag65) == 0 && load<int32_t>(play() + kPlayCounter) >= kStepCounterMin &&
                load<int32_t>(record + kStateCounter) >= kStepCounterMin) {
                store<uint8_t>(play() + kPlayStep, 1);
            }
        } else if (step == kStepSecond) {
            if (load<int8_t>(record + kStateFlag65) != 0 &&
                static_cast<uint16_t>(load<uint32_t>(record + kStateTeamCode)) ==
                    static_cast<uint16_t>(load<int16_t>(play() + kPlayTeamCode))) {
                store<uint8_t>(play() + kPlayStep, 2);
            }
        }
    }

    // In mode 6 the part heading is the heading from one of the player's parts to the event track entry at the end
    // of the action; otherwise it follows the tracked point's heading.
    if (load<uint8_t>(record + kStateMode) == kModePartHeading) {
        const int32_t part = load<int8_t>(record + kStatePartSelect) == 0 ? kPartB : kPartA;
        const uint32_t partRecord = player + kPlayerParts + kPartSize * static_cast<uint32_t>(part);
        const int32_t entry = op_ftrc(framesLeft);
        const float partX = load<float>(partRecord + kPartX);
        const float partZ = load<float>(partRecord + kPartZ);
        call_game<void>(kTrackPos, ctx.world(), entry, frame[kLocalX], frame[kLocalZ]);
        const float dz = load<float>(frame[kLocalZ]) - partZ;
        const uint32_t routine = load<uint32_t>(context.address);
        const float dx = load<float>(frame[kLocalX]) - partX;
        store<uint32_t>(record + kStatePartHeading, static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz)));
    } else {
        copy_word(kStatePartHeading, kStateTrackedHeading);
    }

    // Frames held (player flag 0x2000) and free.
    if ((load<uint32_t>(player + kPlayerFlags) & kHeldFlag) != 0) {
        store<uint32_t>(record + kStateHeldFrames, 0);
        store<uint32_t>(record + kStateFreeFrames, 0);
        store<uint32_t>(record + kStateHeldCount, load<uint32_t>(record + kStateHeldCount) + 1);
    } else {
        store<uint32_t>(record + kStateHeldFrames, load<uint32_t>(record + kStateHeldFrames) + 1);
        store<uint32_t>(record + kStateFreeFrames, load<uint32_t>(record + kStateFreeFrames) + 1);
        store<uint32_t>(record + kStateHeldCount, 0);
    }

    // Aligned: the play's player is set, is not this one and either the match state's +204 names this one or the
    // reference record's +20 is at least 1.1 and the tangent of the tracked heading plus the reference's angle (+6),
    // times the distance to the tracked point, is within 0.35.
    const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
    const int32_t slopeAngle = load<uint16_t>(record + kStateTrackedHeading) + load<int16_t>(reference + 6);
    const uint32_t index = load<uint32_t>(record + kStateIndex);
    const int8_t playPlayer = load<int8_t>(load<uint32_t>(context.address + kContextPlayRecord) + 126);
    bool aligned = false;
    if (playPlayer != kNone && static_cast<uint32_t>(static_cast<int32_t>(playPlayer)) != index) {
        if (load<uint32_t>(ctx.state() + kMatchStateIndex204) == index) {
            aligned = true;
        } else if (!(kMinReferenceHeight > load<float>(reference + 20))) {
            const uint32_t angle = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(slopeAngle)));
            const float slope = call_game<float>(kTangent, angle) * load<float>(record + kStateTrackedDistance);
            aligned = !(std::fabs(slope) > kAlignedSlope);
        }
    }
    store<uint8_t>(record + kStateAligned, aligned ? 1 : 0);

    store<uint8_t>(record + kStateFlag237, 0);
    store<int8_t>(record + kStateActionCode, load<int8_t>(action + kActionCodeByte));
    call_game<void>(kSampleFieldZones, record);

    // Side latch: in phases 2 and 7, unless the index record names this player with a non-zero word, when the side's
    // mode for the reference point's x is 3.
    bool sideLatched = false;
    const int16_t phase = load<int16_t>(load<uint32_t>(context.address + kContextPhaseRecord) + 16);
    if (phase == kPhaseA || phase == kPhaseB) {
        const auto indexRecord = [&] { return load<uint32_t>(context.address + kContextIndexRecord); };
        const bool namedHere = load<uint32_t>(indexRecord() + 16) == load<uint32_t>(record + kStateIndex);
        if (!namedHere || load<uint32_t>(indexRecord()) == 0) {
            const float referenceX = load<float>(load<uint32_t>(ctx.world() + kWorldReference) + 8);
            const int8_t sideMode = load<int8_t>(ownTeam + (referenceX > 0.0f ? kTeamModeAhead : kTeamModeBehind));
            sideLatched = sideMode == kSideModeLatched;
        }
    }
    store<uint8_t>(record + kStateSideLatch, sideLatched ? 1 : 0);

    call_game<void>(kPairMetrics, record);
    copy_byte(kStatePrevPairCode, kStatePairCode);
    store<uint8_t>(record + kStatePairCode, kPairCodeReset);
    store<int32_t>(record + kStatePairValue, -1);
    store<uint8_t>(record + kStateFlag184, 0);
    store<uint8_t>(record + kStateFlag229, 0);
    store<uint8_t>(record + kStateFlag213, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E5F60, ai_state_frame_refresh, game::player::ai_state_frame_refresh)
