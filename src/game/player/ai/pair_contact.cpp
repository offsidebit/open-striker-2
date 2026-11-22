// Contact planning of the AI. An action option (an object index at +2, a start time at +4 and a rate at +8, a
// mapping flag at +13) is tested against a player: where the player will be when the contact can happen, whether
// the target height suits the reach point of the option's object, and how the distance between the two is shared.
// Object records come from the context's table (+56); their reach points are 12-byte (x, y, z) points at +48, the
// player's byte +17 selecting the one it uses and the AI record's byte +624 the one of objects with flag bit
// +25.0. The context (r14) is the match context.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntryTypeEligible = 0x0C06899A;   // ai_entry_type_eligible(player, object) -> 1 when eligible

constexpr uint32_t kPairTolerance = 0x0C192958;       // float per pair number
constexpr uint32_t kFixedReachTolerance = 0x0C192960;  // float: tolerance of objects with a fixed reach point

constexpr uint32_t kContextWorld = 4;                 // word: world record
constexpr uint32_t kWorldOwnerSide = 14504;           // word: side that owns the ball

constexpr uint32_t kPlayerSide = 12;                  // s8
constexpr uint32_t kPlayerFlag13 = 13;                // s8: zero lets kinds 77..79 use the plain height limit
constexpr uint32_t kPlayerReachIndex = 17;            // s8: index of the object's reach point
constexpr uint32_t kPlayerAi = 3328;                  // word: AI record
constexpr uint32_t kAiFixedReachIndex = 624;          // u8 of the AI record: reach point of fixed-reach objects

constexpr uint32_t kObjectId = 0;                     // word
constexpr uint32_t kObjectClass = 16;                 // u8
constexpr uint32_t kObjectKind = 17;                  // u8
constexpr uint32_t kObjectFlags = 25;                 // s8: bit 0 = fixed reach point
constexpr uint32_t kObjectReachPoints = 48;           // 12-byte points (x, y, z)
constexpr uint32_t kReachPointSize = 12;
constexpr uint32_t kReachPointY = 4;


constexpr uint32_t kCandidateHeight = 24;             // float of the candidate record: height offset of the contact

constexpr uint8_t kKindLowFirst = 77, kKindLowLast = 79;
constexpr uint8_t kKindRising = 17;                   // ids 322..325 need a positive offset
constexpr uint8_t kKindTen = 10, kKindSeven = 7;
constexpr int32_t kRisingFirstId = 322, kRisingLastId = 325;
constexpr int32_t kWideIdA = 362, kWideIdB = 363;
constexpr int32_t kNearSideFirstId = 401, kNearSideLastId = 412;   // always use the doubled pair tolerance
constexpr uint32_t kOtherPairNumberLimit = 2;
constexpr uint8_t kOtherModePlain = 2;
constexpr int32_t kOtherCodePlain = 6;

constexpr float kLowKindHeight = 0x1.6CCCCCp+1f;      // 2.8499999 (0x40366666)
constexpr float kWindow = 0x1.333332p-2f;             // 0.29999998 (0x3E999999)
constexpr float kWideWindow = 0x1.333332p-1f;         // 0.59999996 (0x3F199999)
constexpr float kNarrowWindow = 0x1.333332p-3f;       // 0.14999999 (0x3E199999)


constexpr uint32_t kTimeLeft = 0x0C0682A0;            // ai_time_left_for_entry(player, entry, now) -> frames
constexpr uint32_t kPairPositions = 0x0C068FF4;       // player_pair_positions(first, second, &firstOut, &secondOut)
constexpr uint32_t kRatioRoundUp = 0x0C109E6A;        // ratio_round_up(a, b): a / b in whole units, rounded up
constexpr uint32_t kContactHeightOk = 0x0C06675C;     // ai_contact_height_ok below
constexpr uint32_t kProbeAdvance = 0x0C0DA91A;        // player_probe_advance(player, endFrame)
constexpr uint32_t kRotateByAngle = 0x0C109EB0;       // vec_rotate2_angle(out, in, angle)
constexpr uint32_t kPlaceAtTurnedAnchor = 0x0C068CB8; // (player, objectIndex, flags, heading, dx, dz; useAnchorA)
constexpr uint32_t kPlaceAtKindAnchor = 0x0C068D30;   // ai_place_at_kind_anchor(player, objectIndex, flags, ...)
constexpr uint32_t kInitPlanRecord = 0x0C06584E;      // player_init_scaled_pair_record(record, a, b, tag; c, d)
constexpr uint32_t kPairContactTest = 0x0C066968;     // ai_pair_contact_test(player, plan, candidate)

constexpr uint32_t kPairNumberMap = 0x0C192AF0;       // word per pair number: the pair number of mapped options
constexpr uint32_t kContextObjects = 56;              // word: table of object records per object index
constexpr uint32_t kContextPlaced = 296;              // word: the placed record (a point at +1136..+1144)
constexpr uint32_t kPlacedX = 1136, kPlacedY = 1140, kPlacedZ = 1144;

constexpr uint32_t kPlayerFlags = 24;                 // word: bit 1 mirrors the anchors
constexpr uint32_t kPlayerHeading = 44;               // word: binary angle
constexpr uint32_t kPlayerObjectIndex = 68;           // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position
constexpr uint32_t kPlayerSecondX = 1148, kPlayerSecondZ = 1156;   // floats: a second point
constexpr uint32_t kPlayerFrame = 1184;               // float: animation frame
constexpr uint32_t kPlayerFrameRate = 1192;           // float: frames per step

constexpr uint32_t kEntryEndFrame = 4;                // u16 of the entry

constexpr uint32_t kOptionObjectIndex = 2;            // u16
constexpr uint32_t kOptionStart = 4;                  // float
constexpr uint32_t kOptionRate = 8;                   // float
constexpr uint32_t kOptionMapped = 13;                // u8: 1 maps the pair number and mirrors the anchor

constexpr uint32_t kObjectMode = 24;                  // u8: 2 = no own movement, plain anchor B
constexpr uint32_t kObjectPairNumber = 100;           // word
constexpr uint32_t kObjectContactFrame = 116;         // float

constexpr uint32_t kPointX = 0, kPointY = 4, kPointZ = 8;   // floats of a point

// The plan record (filled by player_init_scaled_pair_record): the two points it joins, a step count and the
// distance share of each side.
constexpr uint32_t kPlanFrom = 0, kPlanTo = 4;        // words: point addresses
constexpr uint32_t kPlanSteps = 8;                    // word
constexpr uint32_t kPlanOwnShare = 0x14;              // float
constexpr uint32_t kPlanOptionShare = 0x24;           // float

constexpr uint32_t kTrackSample = 0x0C071D50;         // match_track_sample_at(world, steps, &x, &y, [&z]) -> 0 without
constexpr uint32_t kTypeRangeFlag = 0x0C067F9C;       // ai_type_range_flag(player) -> 1 when in range for its kind
constexpr uint32_t kSideRelation = 0x0C067A48;        // ai_side_relation_check(stateRecord, player) -> 1/0
constexpr uint32_t kMessageInRange = 0x0C067B0E;      // ai_message_in_range(stateRecord, player, point, option) -> 1/0
constexpr uint32_t kCopyToCandidate = 0x0C065820;     // vec3_copy_to_0x1c(candidate, point)
constexpr uint32_t kPlanPairContact = 0x0C0662C6;     // ai_plan_pair_contact below

constexpr uint32_t kContextState = 8;                 // word: match state record
constexpr uint32_t kContextTeams = 76;                // team record per team slot
constexpr uint32_t kContextPlayers = 196;             // player record per index
constexpr uint32_t kStateHolder = 224;                // word: an index into the player array, -2 for none
constexpr uint32_t kStateClock = 228;                 // word: match clock compared with the candidate's time
constexpr uint32_t kWorldLastTouch = 14496;           // word: copied into the AI state record
constexpr uint32_t kTeamDirection = 76;               // float: the team's playing direction along x

constexpr uint32_t kPlayerTeamSlot = 14;              // s8: index into the context's team records
constexpr uint32_t kAiExclusive = 122;                // s8 of the AI record
constexpr uint32_t kAiStateRecord = 628;              // the AI state record inside the AI record:
constexpr uint32_t kRecordEntry = 0;                  //   word: its entry (u8 mode at +16, id word at +0)
constexpr uint32_t kRecordLastTouch = 108;            //   word: last touch seen
constexpr uint32_t kRecordActive = 113;               //   s8: 1 while active
constexpr uint32_t kEntryMode = 16;                   // u8 of the state record's entry

constexpr uint32_t kCandidateUsable = 4;              // u8: cleared when the option cannot be used
constexpr uint32_t kCandidateOffsetX = 40, kCandidateOffsetZ = 44;   // floats: track point minus turned reach point
constexpr uint32_t kCandidateLead = 48;               // word: candidate time minus match clock

constexpr uint8_t kEntryModeExclusive = 2;
constexpr uint8_t kObjectClassExclusive = 5;          // with entry mode 2 and the AI's +122 set: option excluded
constexpr uint8_t kObjectClassHolder = 4;
constexpr int32_t kNoHolder = -2;
constexpr int32_t kRolePairA = 16, kRolePairB = 12;   // the pair numbers ai_entry_type_eligible accepts
constexpr int32_t kLeadLimit = 2;
constexpr int32_t kHolderIds[] = {275, 897, 898, 899, 276, 277, 278};
constexpr float kAheadLimit = 47.375f;                // 0x423D8000

// Locals of the original frame, which the callees see.
constexpr uint32_t kLocalOwnIndex = 0;                 // s16 object index, later the flags word
constexpr uint32_t kLocalFlags = 0;
constexpr uint32_t kLocalOwnReach = 4;                 // float, from player_pair_positions
constexpr uint32_t kLocalEntry = 8;
constexpr uint32_t kLocalTotalCover = 12;
constexpr uint32_t kLocalOptionReach = 16;             // float, from player_pair_positions
constexpr uint32_t kLocalStepLength = 20;
constexpr uint32_t kLocalDistance = 24;
constexpr uint32_t kLocalFrames = 28;
constexpr uint32_t kLocalPairNumber = 32;
constexpr uint32_t kLocalOptionCover = 36;
constexpr uint32_t kLocalOwnCover = 40;
constexpr uint32_t kLocalTimeLeft = 44;
constexpr uint32_t kLocalVector = 48;                  // three floats
constexpr uint32_t kLocalPoint = 52;                   // three floats (overlapping the vector)
constexpr uint32_t kLocalPlan = 64;                    // the plan record

constexpr int32_t kObjectIndexLimit = 928;
constexpr uint8_t kObjectModeFixed = 2;
constexpr uint32_t kFlagMirror = 2;
constexpr float kDefaultFrameRate = 0x1.999998p-4f;   // 0.099999994 (0x3DCCCCCC)
constexpr float kTinyLength = 0x1.AD7F28p-24f;        // 1e-7 (0x33D6BF94): squared lengths below count as zero

float reach_height(uint32_t object, uint32_t index) {
    return load<float>(object + kObjectReachPoints + kReachPointSize * index + kReachPointY);
}

}  // namespace

// ai_test_option_contact @0C065E8C: tests the option (fifth argument) for `player` and fills the candidate (sixth argument).
// The ball track is sampled where the option's object can make contact - the option's steps to the object's contact
// frame plus the player's steps to its entry - and the option is then planned with ai_plan_pair_contact at the
// option's own contact time. Results: 8 when the AI state record is active but out of range, 9 without a track
// point, 7 when the state record's entry and the object rule each other out or its message is in range, else the
// plan's result - turned into 6 for kind-10 objects whose point lies ahead (beyond 47.375 and the player along the
// team's direction), into 0 when the candidate's time is not ahead of the match clock by more than 2 (unless the
// object allows it, bit +25.0) or into 7 against a holder playing ids 275..278/897..899 with a kind-4 object. A
// successful plan copies the track point into the candidate with its offset from the turned reach point (+40,
// +44). For results 0 and 1 the state record notes the world's last touch, as long as an active record is still in
// range.
int32_t ai_test_option_contact(uint32_t player, uint32_t entry, uint32_t /*unused*/, uint32_t headingOffset,
                               ContextPointer context) {
    const uint32_t ctx = context.address;
    const uint32_t option = stack_argument<uint32_t>(0);
    const uint32_t candidate = stack_argument<uint32_t>(1);
    // Six saved registers, three saved floats, the return address and 40 bytes of locals: the entry (+0), the
    // heading offset (+4), the AI record (+8), a turned reach point (+12..+20) and the track point (+28..+36).
    GuestFrame frame(80);
    const uint32_t savedEntry = frame[0], savedHeadingOffset = frame[4], savedAi = frame[8];
    const uint32_t turned = frame[12], track = frame[28];

    store<uint32_t>(savedEntry, entry);
    store<uint32_t>(savedHeadingOffset, headingOffset);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<uint32_t>(savedAi, ai);
    const uint32_t stateRecord = ai + kAiStateRecord;
    const uint32_t objectIndex = load<uint16_t>(option + kOptionObjectIndex);
    const uint32_t object = load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * objectIndex);
    const float frameRate = load<float>(player + kPlayerFrameRate);
    const float step = frameRate == 0.0f ? kDefaultFrameRate : frameRate;

    const float timeLeft = call_game<float>(kTimeLeft, player, load<uint32_t>(savedEntry),
                                            load<float>(player + kPlayerFrame));
    const int32_t optionSteps = call_game<int32_t>(
        kRatioRoundUp, load<float>(object + kObjectContactFrame) - load<float>(option + kOptionStart),
        load<float>(option + kOptionRate));
    const int32_t ownSteps = call_game<int32_t>(kRatioRoundUp, timeLeft, step);
    const float steps = static_cast<float>(optionSteps) + static_cast<float>(ownSteps);

    if (load<int8_t>(stateRecord + kRecordActive) == 1 && call_game<int32_t>(kTypeRangeFlag, player) == 0) {
        store<uint8_t>(candidate + kCandidateUsable, 0);
        return 8;
    }
    {
        PushedWords pushed{track + kPointZ};
        const int32_t sampled = call_game<int32_t>(kTrackSample, load<uint32_t>(ctx + kContextWorld),
                                                   static_cast<int32_t>(op_ftrc(steps)), track + kPointX,
                                                   track + kPointY);
        if (sampled == 0) {
            store<uint8_t>(candidate + kCandidateUsable, 0);
            return 9;
        }
    }

    bool excluded = load<uint8_t>(load<uint32_t>(stateRecord + kRecordEntry) + kEntryMode) == kEntryModeExclusive &&
                    load<uint8_t>(object + kObjectClass) == kObjectClassExclusive &&
                    load<int8_t>(load<uint32_t>(savedAi) + kAiExclusive) == 1;
    if (!excluded) {
        excluded = call_game<int32_t>(kSideRelation, stateRecord, player) == 1 &&
                   call_game<int32_t>(kMessageInRange, stateRecord, player, track, option) == 1;
    }
    if (excluded) {
        store<uint8_t>(candidate + kCandidateUsable, 0);
        return 7;
    }

    const float start = load<float>(option + kOptionStart);
    const int32_t contactSteps = call_game<int32_t>(kRatioRoundUp, load<float>(object + kObjectContactFrame) - start,
                                                    load<float>(option + kOptionRate));
    const float contactTime = load<float>(option + kOptionRate) * static_cast<float>(contactSteps) + start;
    int32_t result;
    {
        PushedWords pushed{candidate, track};
        result = call_game<int32_t>(kPlanPairContact, player, load<uint32_t>(savedEntry),
                                    load<uint32_t>(savedHeadingOffset), option, contactTime);
    }

    if ((result & 0xFF) == 1) {
        const int32_t holder = load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateHolder);
        if (load<uint8_t>(object + kObjectKind) == kKindTen &&
            load<int32_t>(object + kObjectPairNumber) != kRolePairA &&
            load<int32_t>(object + kObjectPairNumber) != kRolePairB) {
            const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
            const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(teamSlot));
            const float direction = load<float>(team + kTeamDirection);
            const float ahead = direction * load<float>(track + kPointX);
            if (ahead > kAheadLimit && ahead > direction * load<float>(player + kPlayerX)) result = 6;
        }
        if ((result & 0xFF) == 1 && holder != kNoHolder && holder != load<int8_t>(player + kPlayerSide)) {
            if (!(load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateClock) > load<int32_t>(candidate))) {
                const int32_t lead = static_cast<int32_t>(
                    load<uint32_t>(candidate) - load<uint32_t>(load<uint32_t>(ctx + kContextState) + kStateClock));
                store<int32_t>(candidate + kCandidateLead, lead);
                if (lead > kLeadLimit || (load<int8_t>(object + kObjectFlags) & 1) != 1) result = 0;
            } else {
                const uint32_t holderPlayer =
                    load<uint32_t>(ctx + kContextPlayers + 4 * static_cast<uint32_t>(holder));
                const uint32_t holderRecord = load<uint32_t>(holderPlayer + kPlayerAi) + kAiStateRecord;
                if (load<int8_t>(holderRecord + kRecordActive) == 1) {
                    const int32_t id = load<int32_t>(load<uint32_t>(holderRecord + kRecordEntry));
                    bool listed = false;
                    for (const int32_t candidateId : kHolderIds) listed = listed || id == candidateId;
                    if (listed && load<uint8_t>(object + kObjectClass) == kObjectClassHolder &&
                        load<int32_t>(object + kObjectPairNumber) != kRolePairA &&
                        load<int32_t>(object + kObjectPairNumber) != kRolePairB) {
                        result = 7;
                    }
                }
            }
        }

        call_game<void>(kCopyToCandidate, candidate, track);
        const uint32_t reachIndex = static_cast<uint32_t>(load<int8_t>(player + kPlayerReachIndex));
        const uint32_t headingWord = load<uint32_t>(player + kPlayerHeading);
        const uint32_t heading = (headingWord + load<uint32_t>(savedHeadingOffset)) & 0xFFFF;
        const uint32_t reach = object + kObjectReachPoints + kReachPointSize * reachIndex;
        store<float>(turned + kPointX, load<float>(reach + kPointX));
        store<float>(turned + 4, load<float>(reach + kPointZ));
        store<float>(turned + 8, -1.0f);
        call_game<void>(kRotateByAngle, turned, turned, heading);
        store<float>(candidate + kCandidateOffsetX, load<float>(track + kPointX) - load<float>(turned));
        store<float>(candidate + kCandidateOffsetZ, load<float>(track + kPointZ) - load<float>(turned + 4));
    }

    if ((result & 0xFF) > 1) return result;
    if (load<int8_t>(stateRecord + kRecordActive) == 1 && call_game<int32_t>(kTypeRangeFlag, player) != 1) {
        return result;
    }
    const uint32_t lastTouch = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldLastTouch);
    store<uint32_t>(stateRecord + kRecordLastTouch, lastTouch);
    return result;
}

// ai_plan_pair_contact @0C0662C6: plans a contact between `player` (its entry `entry`, time `time`) and an action option
// and runs the pair contact test on the plan, returning its result (1 within reach, 3/4 not), or 0 when an object
// index is out of range or a rate is not positive, 6 when neither side moves and 5 when the target point's height
// (+4 of the fifth argument) does not suit the option's object. The context's placed record is moved one step
// along the heading (contact more than a step away) or set from the player's position and second point, then put
// at the option object's anchor. A plan record joining that point and the target, with the heading and both
// objects, gets the step counts and the share of the distance each side covers, and goes to ai_pair_contact_test
// with the candidate (sixth argument).
int32_t ai_plan_pair_contact(uint32_t player, uint32_t entry, uint32_t headingOffset, uint32_t option, float time,
                             ContextPointer context) {
    const uint32_t ctx = context.address;
    const uint32_t target = stack_argument<uint32_t>(0);
    const uint32_t candidate = stack_argument<uint32_t>(1);
    // Six saved registers, four saved floats, the return address and 112 bytes of locals (see kLocal*).
    GuestFrame frame(156);

    store<uint32_t>(frame[kLocalEntry], entry);
    if (load<int16_t>(player + kPlayerObjectIndex) > kObjectIndexLimit) return 0;
    if (static_cast<int32_t>(load<uint16_t>(option + kOptionObjectIndex)) > kObjectIndexLimit) return 0;
    if (!(load<float>(player + kPlayerFrameRate) > 0.0f)) return 0;
    if (!(load<float>(option + kOptionRate) > 0.0f)) return 0;

    const uint32_t objects = load<uint32_t>(ctx + kContextObjects);
    const int16_t ownIndex = load<int16_t>(player + kPlayerObjectIndex);
    store<int16_t>(frame[kLocalOwnIndex], ownIndex);
    const uint32_t ownObject = load<uint32_t>(objects + 4 * static_cast<uint32_t>(static_cast<int32_t>(ownIndex)));
    const uint32_t optionIndexWord = load<uint16_t>(option + kOptionObjectIndex);
    const uint32_t optionObject = load<uint32_t>(objects + 4 * optionIndexWord);
    const float frameRate = load<float>(player + kPlayerFrameRate);
    const uint32_t headingWord = load<uint32_t>(player + kPlayerHeading);
    const float step = frameRate == 0.0f ? kDefaultFrameRate : frameRate;
    const uint32_t heading = (headingWord + headingOffset) & 0xFFFF;

    // The contact time: the entry's time left measured from the own object's contact frame when that lies ahead of
    // the player's frame, else from the player's frame.
    store<float>(frame[kLocalTimeLeft], call_game<float>(kTimeLeft, player, entry, load<float>(player + kPlayerFrame)));
    float contactTime = load<float>(ownObject + kObjectContactFrame);
    if (contactTime > load<float>(player + kPlayerFrame)) {
        contactTime = call_game<float>(kTimeLeft, player, load<uint32_t>(frame[kLocalEntry]), contactTime);
    } else {
        contactTime = load<float>(frame[kLocalTimeLeft]);
    }

    uint32_t pairNumber;
    if (load<uint8_t>(option + kOptionMapped) == 1) {
        pairNumber = load<uint32_t>(kPairNumberMap + 4 * load<uint32_t>(optionObject + kObjectPairNumber));
    } else {
        pairNumber = load<uint32_t>(optionObject + kObjectPairNumber);
    }
    store<uint32_t>(frame[kLocalPairNumber], pairNumber);

    // Distance each side covers: its per-step reach times the whole steps it has left.
    call_game<void>(kPairPositions, ownObject, optionObject, frame[kLocalOwnReach], frame[kLocalOptionReach]);
    float ownCover = 0.0f;
    if (load<uint8_t>(ownObject + kObjectMode) != kObjectModeFixed) {
        const int32_t steps = call_game<int32_t>(kRatioRoundUp, contactTime, step);
        ownCover = load<float>(frame[kLocalOwnReach]) * static_cast<float>(steps);
    }
    store<float>(frame[kLocalOwnCover], ownCover);
    const int32_t optionSteps =
        call_game<int32_t>(kRatioRoundUp, time - load<float>(option + kOptionStart), load<float>(option + kOptionRate));
    const float optionCover = load<float>(frame[kLocalOptionReach]) * static_cast<float>(optionSteps);
    store<float>(frame[kLocalOptionCover], optionCover);
    store<float>(frame[kLocalTotalCover], load<float>(frame[kLocalOwnCover]) + optionCover);
    if (load<float>(frame[kLocalTotalCover]) == 0.0f) return 6;

    {
        PushedWords pushed{candidate};
        const uint32_t pairNumberSaved = load<uint32_t>(frame[kLocalPairNumber]);
        const int32_t heightOk = call_game<int32_t>(kContactHeightOk, player, optionObject, ownObject,
                                                    pairNumberSaved, load<float>(target + kPointY));
        if (heightOk == 0) return 5;
    }

    const uint32_t placed = load<uint32_t>(ctx + kContextPlaced);
    uint32_t flags = load<uint32_t>(player + kPlayerFlags);
    if (load<uint8_t>(option + kOptionMapped) == 1) {
        flags |= kFlagMirror;
    } else {
        flags &= ~kFlagMirror;
    }
    // The contact time rounded up to whole frames.
    const float truncated = static_cast<float>(static_cast<int32_t>(op_ftrc(contactTime)));
    store<uint32_t>(frame[kLocalFlags], flags);
    const float frames = truncated == contactTime ? contactTime : truncated + 1.0f;
    store<float>(frame[kLocalFrames], frames);

    if (frames > step) {
        // More than a step away: after the animation probe has run to the entry's end frame, the placed record
        // moves along the heading by its distance from the player spread over the frames.
        const uint32_t endFrame = load<uint16_t>(load<uint32_t>(frame[kLocalEntry]) + kEntryEndFrame);
        call_game<void>(kProbeAdvance, player, static_cast<float>(endFrame));
        store<float>(frame[kLocalVector], load<float>(placed + kPlacedX) - load<float>(player + kPlayerX));
        store<float>(frame[kLocalVector + 4], load<float>(placed + kPlacedZ) - load<float>(player + kPlayerZ));
        store<float>(frame[kLocalVector + 8], -1.0f);
        float length = load<float>(frame[kLocalVector + 8]);
        if (0.0f > length) {
            const float dz = load<float>(frame[kLocalVector + 4]);
            const float dx = load<float>(frame[kLocalVector]);
            length = 0.0f;
            if (!(kTinyLength > dx * dx + dz * dz)) {
                const float dzAgain = load<float>(frame[kLocalVector + 4]);
                const float dxAgain = load<float>(frame[kLocalVector]);
                length = std::sqrt(dxAgain * dxAgain + dzAgain * dzAgain);
            }
        }
        store<float>(frame[kLocalStepLength], length / load<float>(frame[kLocalFrames]));
        store<float>(frame[kLocalVector], 0.0f);
        store<float>(frame[kLocalVector + 4], load<float>(frame[kLocalStepLength]));
        store<float>(frame[kLocalVector + 8], -1.0f);
        call_game<void>(kRotateByAngle, frame[kLocalVector], frame[kLocalVector], heading);
        store<float>(placed + kPlacedX, load<float>(placed + kPlacedX) + load<float>(frame[kLocalVector]));
        store<float>(placed + kPlacedZ, load<float>(placed + kPlacedZ) + load<float>(frame[kLocalVector + 4]));
    } else {
        // Within a step: the player's position plus its offset from the second point (+1148), turned by the
        // heading.
        store<float>(frame[kLocalVector], load<float>(player + kPlayerX) - load<float>(player + kPlayerSecondX));
        store<float>(frame[kLocalVector + 4], load<float>(player + kPlayerZ) - load<float>(player + kPlayerSecondZ));
        store<float>(frame[kLocalVector + 8], -1.0f);
        call_game<void>(kRotateByAngle, frame[kLocalVector], frame[kLocalVector], heading);
        store<float>(placed + kPlacedX, load<float>(player + kPlayerX) + load<float>(frame[kLocalVector]));
        store<float>(placed + kPlacedZ, load<float>(player + kPlayerZ) + load<float>(frame[kLocalVector + 4]));
    }

    // The placed record is then put at the option object's anchor: its pair number selects the plain anchor
    // (chosen by the object's mode) or the anchor plus the player's kind offset, which also gives it a height.
    const uint32_t optionIndex = load<uint16_t>(option + kOptionObjectIndex);
    if (load<uint32_t>(frame[kLocalPairNumber]) == 0) {
        const uint32_t useAnchorA = load<uint8_t>(optionObject + kObjectMode) == kObjectModeFixed ? 0 : 1;
        {
            PushedWords pushed{useAnchorA};
            call_game<void>(kPlaceAtTurnedAnchor, player, optionIndex, load<uint32_t>(frame[kLocalFlags]), heading,
                            load<float>(placed + kPlacedX), load<float>(placed + kPlacedZ));
        }
        store<float>(frame[kLocalPoint], load<float>(placed + kPlacedX));
        store<float>(frame[kLocalPoint + 4], 0.0f);
    } else {
        call_game<void>(kPlaceAtKindAnchor, player, optionIndex, load<uint32_t>(frame[kLocalFlags]), heading,
                        load<float>(placed + kPlacedX), load<float>(placed + kPlacedZ));
        store<float>(frame[kLocalPoint], load<float>(placed + kPlacedX));
        store<float>(frame[kLocalPoint + 4], load<float>(placed + kPlacedY));
    }
    store<float>(frame[kLocalPoint + 8], load<float>(placed + kPlacedZ));

    const uint32_t plan = frame[kLocalPlan];
    {
        PushedWords pushed{optionObject, ownObject};
        call_game<void>(kInitPlanRecord, plan, frame[kLocalPoint], target, heading);
    }
    const uint32_t from = load<uint32_t>(plan + kPlanFrom);
    const uint32_t to = load<uint32_t>(plan + kPlanTo);
    const float dz = load<float>(from + kPointZ) - load<float>(to + kPointZ);
    const float dx = load<float>(from + kPointX) - load<float>(to + kPointX);
    const float squared = dx * dx + dz * dz;
    store<float>(frame[kLocalDistance], kTinyLength > squared ? 0.0f : std::sqrt(squared));

    // Each side's share of the distance per step, and the total step count.
    uint32_t totalSteps = 0;
    if (load<float>(frame[kLocalOwnReach]) > 0.0f && contactTime > 0.0f) {
        const float steps = static_cast<float>(call_game<int32_t>(kRatioRoundUp, contactTime, step));
        const float scaled = load<float>(frame[kLocalTotalCover]) * steps;
        totalSteps = op_ftrc(steps);
        store<float>(plan + kPlanOwnShare, scaled == 0.0f ? 0.0f
                                                          : (load<float>(frame[kLocalOwnCover]) *
                                                             load<float>(frame[kLocalDistance])) / scaled);
    } else {
        store<float>(plan + kPlanOwnShare, 0.0f);
    }
    store<uint32_t>(plan + kPlanSteps, totalSteps);
    if (time > load<float>(option + kOptionStart)) {
        const int32_t wholeSteps = call_game<int32_t>(kRatioRoundUp, time - load<float>(option + kOptionStart),
                                                      load<float>(option + kOptionRate));
        const float steps = static_cast<float>(wholeSteps);
        const float scaled = load<float>(frame[kLocalTotalCover]) * steps;
        const uint32_t whole = op_ftrc(steps);
        store<float>(plan + kPlanOptionShare, scaled == 0.0f ? 0.0f
                                                             : (load<float>(frame[kLocalOptionCover]) *
                                                                load<float>(frame[kLocalDistance])) / scaled);
        store<uint32_t>(plan + kPlanSteps, load<uint32_t>(plan + kPlanSteps) + whole);
    }
    return call_game<int32_t>(kPairContactTest, player, plan, candidate);
}

// ai_contact_height_ok @0C06675C: 1 when `height` is playable by `object` for pair number `pair` (always for pair 0).
// Kinds 77..79 of a player with +13 clear only need the height not above 2.85. Eligible objects compare the height
// with their reach point: rising objects (kind 17, ids 322..325) need it 0..0.3 above, ids 362/363 of kinds 10 and 7
// within 0.6, kinds 10 and 7 when `other` has a pair number above 2 (mode not 2, code not 6) within 0.15 -
// handing back offset 0 - and everything else within 0.3; on success the offset goes into the candidate's +24.
// Other objects only test the squared offset against a squared tolerance: the fixed one for fixed-reach objects,
// else the pair's, doubled twice for ids 401..412 or against a side that does not own the ball.
int32_t ai_contact_height_ok(uint32_t player, uint32_t object, uint32_t other, uint32_t pair, float height,
                             ContextPointer context) {
    const uint32_t candidate = stack_argument<uint32_t>(0);
    // Three saved registers, a saved float, the return address and the pair number kept at +0.
    GuestFrame frame(24);
    const uint32_t savedPair = frame[0];
    store<uint32_t>(savedPair, pair);
    if (pair == 0) return 1;

    if (load<int8_t>(player + kPlayerFlag13) == 0 && load<uint8_t>(object + kObjectKind) >= kKindLowFirst &&
        !(load<uint8_t>(object + kObjectKind) > kKindLowLast)) {
        return height > kLowKindHeight ? 0 : 1;
    }

    if (call_game<int32_t>(kEntryTypeEligible, player, object) == 1) {
        const uint32_t reachIndex = static_cast<uint32_t>(load<int8_t>(player + kPlayerReachIndex));
        float offset = height - reach_height(object, reachIndex);
        const uint8_t kind = load<uint8_t>(object + kObjectKind);
        bool withinPlainWindow = true;   // the closing test: |offset| within 0.3
        if (kind == kKindRising) {
            const int32_t id = load<int32_t>(object + kObjectId);
            if (id >= kRisingFirstId && id <= kRisingLastId) {
                if (!(offset > 0.0f)) return 0;
                if (!(kWindow > offset)) return 0;
                withinPlainWindow = false;
            }
        } else if (kind == kKindTen || kind == kKindSeven) {
            const int32_t id = load<int32_t>(object + kObjectId);
            if (id == kWideIdA || id == kWideIdB) {
                if (std::fabs(offset) > kWideWindow) return 0;
                withinPlainWindow = false;
            } else if (load<uint32_t>(other + kObjectPairNumber) > kOtherPairNumberLimit &&
                       load<uint8_t>(other + kObjectClass) != kOtherModePlain &&
                       load<int32_t>(other + kObjectId) != kOtherCodePlain) {
                offset = std::fabs(offset);
                if (offset > kNarrowWindow) return 0;
                store<float>(candidate + kCandidateHeight, 0.0f);
                return 1;
            }
        }
        if (withinPlainWindow && std::fabs(offset) > kWindow) return 0;
        store<float>(candidate + kCandidateHeight, offset);
        return 1;
    }

    if ((load<int8_t>(object + kObjectFlags) & 1) == 1) {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        const float offset = height - reach_height(object, load<uint8_t>(ai + kAiFixedReachIndex));
        const float tolerance = load<float>(kFixedReachTolerance);
        return offset * offset > tolerance * tolerance ? 0 : 1;
    }

    const int32_t id = load<int32_t>(object + kObjectId);
    float factor = 1.0f;
    if (id >= kNearSideFirstId && !(id > kNearSideLastId)) {
        factor = 2.0f;
    } else {
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        if (load<int32_t>(world + kWorldOwnerSide) != load<int8_t>(player + kPlayerSide)) factor = 2.0f;
    }
    const uint32_t reachIndex = static_cast<uint32_t>(load<int8_t>(player + kPlayerReachIndex));
    const float offset = height - reach_height(object, reachIndex);
    const float tolerance = load<float>(kPairTolerance + 4 * load<uint32_t>(savedPair));
    const float limit = ((tolerance * tolerance) * factor) * factor;
    return offset * offset > limit ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C065E8C, ai_test_option_contact, game::player::ai_test_option_contact)
VS2_GAME_FUNCTION(0x0C0662C6, ai_plan_pair_contact, game::player::ai_plan_pair_contact)
VS2_GAME_FUNCTION(0x0C06675C, ai_contact_height_ok, game::player::ai_contact_height_ok)
