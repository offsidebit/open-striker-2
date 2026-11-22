// A turn toward a point by an animated step (the AI record's linked descriptor of kind 3, while the world's
// reference record has its +20 float below 3.47): the point is either a position the team record keeps (+524/+528,
// team states 6 and 7 while the team's +544 float is at most 5) or, for team states 2..4, the event-track point a
// number of entries ahead (the time left in the current track step over a rate, rounded up). The player faces its
// heading plus the current descriptor's turn offset; when the bearing from its anchor (the linked descriptor's
// +40/+44 offset turned by that facing) to the point is more than 4095 off the facing plus the linked descriptor's
// turn offset (each offset mirrored by its own flag), the team's heading word +96 turns
// by an eighth (8191) toward it, a step counter cycles through 1..8, and the turn animation is resolved and applied
// through the action pipeline. Returns 1 when it did that, else 0.
#include "abi.h"
#include "guest.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRatioRoundUp = 0x0C109E6A;    // ratio_round_up(a, b): a / b in whole units, rounded up
constexpr uint32_t kTrackPoint = 0x0C071E08;      // match_track_point(world, entry, out x/z)
constexpr uint32_t kRotate2 = 0x0C109EB0;         // vec_rotate2_angle(out, in, angle)
constexpr uint32_t kAdd2 = 0x0C109E9C;            // vec_add2(out, a, b)
constexpr uint32_t kDispatchKind = 0x0C0ED614;    // anim_key_dispatch(record, player, descriptor, mode) + kind pointer
constexpr uint32_t kResolveAction = 0x0C0616AE;   // ai_pipeline_resolve_action_word(record, player, action, value) + three pushed words
constexpr uint32_t kResetOnStateEntry = 0x0C070378;  // ai_reset_on_state_entry(record, player, mode)
constexpr uint32_t kApplyAction = 0x0C061078;     // ai_pipeline_apply_action(record, player, value, action) + four pushed words

constexpr uint32_t kTrackSteps = 0x0C1A092C;      // words: per step id, a record whose u16 +0 is the step length

// Match context (r14).
constexpr uint32_t kContextAngle = 0;          // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextWorld = 4;          // word: world record
constexpr uint32_t kWorldReference = 14488;    // word: record whose float +20 gates the turn
constexpr uint32_t kReferenceValue = 20;

// AI record.
constexpr uint32_t kRecordDescriptor = 0;      // word: current descriptor
constexpr uint32_t kRecordLinked = 4;          // word: linked descriptor
constexpr uint32_t kRecordStepCount = 80;      // byte: the turn step counter, 1..8
constexpr uint32_t kRecordByte82 = 82;         // byte: kept across the action pipeline
constexpr uint32_t kRecordKindByte = 197;      // byte: the kind handed to the animation dispatch
constexpr uint32_t kRecordLinkedFlag = 208;    // byte: must be 1
constexpr uint32_t kRecordStepId = 210;        // u16: index into kTrackSteps
constexpr uint32_t kRecordStepTime = 212;      // float: time spent in the step
constexpr uint32_t kRecordStepRate = 216;      // float: divisor handed to ratio_round_up
constexpr uint32_t kRecordMirrorLinked = 221;  // byte: non-zero mirrors the linked descriptor's turn

// Descriptors.
constexpr uint32_t kDescriptorKind = 17;       // byte: 3 for this turn
constexpr uint32_t kDescriptorFlags = 25;      // byte: 0x20 - the action is reset instead of applied
constexpr uint32_t kDescriptorAnchorX = 40, kDescriptorAnchorZ = 44;  // floats
constexpr uint32_t kDescriptorTurn = 84;       // word: heading offset

// Player record.
constexpr uint32_t kPlayerFlags = 24;          // word: bit 1 mirrors the current descriptor's turn
constexpr uint32_t kPlayerHeading = 44;        // word
constexpr uint32_t kPlayerAction = 68;         // s16: action in progress
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerTeam = 0xD00;        // word: team record

// Team record.
constexpr uint32_t kTeamHeading = 96;          // word
constexpr uint32_t kTeamPointX = 524, kTeamPointZ = 528;  // floats
constexpr uint32_t kTeamDistance = 544;        // float
constexpr uint32_t kTeamState = 964;           // byte: AI state code

constexpr float kReferenceLimit = 0x1.BC71C4p+1f;  // game value 3.47222185
constexpr float kTeamDistanceLimit = 5.0f;
constexpr float kNegativeZero = -0.0f;             // the original adds it to both coordinates
constexpr uint32_t kMaxGap = 4095;
constexpr int32_t kTurnStep = 8191;
constexpr uint8_t kStepFirst = 1, kStepLast = 8;
constexpr uint8_t kDescriptorKindTurn = 3;

uint32_t byte_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }

}  // namespace

// ai_step_turn_to_point
int32_t step_turn_to_point(uint32_t record, uint32_t player, ContextPointer context) {
    // Locals of the original's frame.
    constexpr uint32_t kKind = 0;            // byte: kind for the animation dispatch; later the saved heading
    constexpr uint32_t kWanted = 4;          // word: heading the bearing is compared with
    constexpr uint32_t kTurned = 8;          // two floats: the anchor turned by the player's heading
    constexpr uint32_t kPosition = 24;       // two floats: the player's position
    constexpr uint32_t kAnchorPoint = 32;    // two floats: position plus turned anchor
    constexpr uint32_t kAnchor = 40;         // three floats: the descriptor's anchor and -1
    constexpr uint32_t kOffset = 56;         // three floats: the point minus the anchor point, and -1
    constexpr uint32_t kStepCount = 72, kByte82 = 73;  // bytes: working copies of the record's +80 / +82
    constexpr uint32_t kAction = 76;         // the resolved action word
    constexpr uint32_t kPoint = 80;          // two floats: the point turned toward
    const uint32_t ctx = context.address;
    GuestFrame frame(116);  // five saved registers, a saved float, return address and 88 bytes of locals
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);

    if (load<uint8_t>(record + kRecordLinkedFlag) != 1) return 0;
    if (load<uint8_t>(load<uint32_t>(record + kRecordLinked) + kDescriptorKind) != kDescriptorKindTurn) return 0;
    const uint32_t reference = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldReference);
    if (!(kReferenceLimit > load<float>(reference + kReferenceValue))) return 0;

    const uint8_t teamState = load<uint8_t>(team + kTeamState);
    if (!(load<float>(team + kTeamDistance) > kTeamDistanceLimit) && (teamState == 7 || teamState == 6)) {
        const float z = load<float>(team + kTeamPointZ);
        store<float>(frame[kPoint], load<float>(team + kTeamPointX));
        store<float>(frame[kPoint + 4], z);
    } else if (teamState == 2 || teamState == 3 || teamState == 4) {
        const uint32_t stepId = load<uint16_t>(record + kRecordStepId);
        const uint32_t step = load<uint32_t>(kTrackSteps + 4 * stepId);
        const float stepLength = static_cast<float>(static_cast<int32_t>(load<uint16_t>(step)));
        const float remaining = stepLength - load<float>(record + kRecordStepTime);
        const uint32_t ahead = call_game<uint32_t>(kRatioRoundUp, remaining, load<float>(record + kRecordStepRate));
        call_game<void>(kTrackPoint, load<uint32_t>(ctx + kContextWorld), ahead, frame[kPoint]);
    } else {
        return 0;
    }

    store<uint8_t>(frame[kByte82], load<uint8_t>(record + kRecordByte82));
    store<uint8_t>(frame[kStepCount], load<uint8_t>(record + kRecordStepCount));
    uint32_t ownTurn = load<uint32_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorTurn);
    uint32_t linkedTurn = load<uint32_t>(load<uint32_t>(record + kRecordLinked) + kDescriptorTurn);
    if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) ownTurn = 0 - ownTurn;
    if (load<uint8_t>(record + kRecordMirrorLinked) != 0) linkedTurn = 0 - linkedTurn;
    const uint32_t facing = (load<uint32_t>(player + kPlayerHeading) + ownTurn) & 0xFFFF;
    store<uint32_t>(frame[kWanted], (facing + linkedTurn) & 0xFFFF);

    const uint32_t linked = load<uint32_t>(record + kRecordLinked);
    const float anchorZ = load<float>(linked + kDescriptorAnchorZ);
    store<float>(frame[kAnchor], load<float>(linked + kDescriptorAnchorX));
    store<float>(frame[kAnchor + 4], anchorZ);
    store<float>(frame[kAnchor + 8], -1.0f);
    const float playerZ = load<float>(player + kPlayerZ);
    const float playerX = load<float>(player + kPlayerX);
    store<float>(frame[kPosition], playerX);
    store<float>(frame[kPosition + 4], playerZ);
    // The original leaves the player's z in the first float argument register; the action pipeline's callees read
    // whatever is there when the bearing is not computed below.
    g_cpu.fr.f[4] = playerZ;
    call_game<void>(kRotate2, frame[kTurned], frame[kAnchor], facing);
    call_game<void>(kAdd2, frame[kAnchorPoint], frame[kPosition], frame[kTurned]);
    store<float>(frame[kOffset], load<float>(frame[kPoint]) - load<float>(frame[kAnchorPoint]));
    store<float>(frame[kOffset + 4], load<float>(frame[kPoint + 4]) - load<float>(frame[kAnchorPoint + 4]));
    store<float>(frame[kOffset + 8], -1.0f);

    // The third component is always -1; the original tests it anyway, and its other arm reads the word after the
    // offset, which this function never writes.
    uint32_t bearing;
    if (0.0f > load<float>(frame[kOffset + 8])) {
        const float z = load<float>(frame[kOffset + 4]) + kNegativeZero;
        const float x = load<float>(frame[kOffset]) + kNegativeZero;
        const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
        bearing = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angleFunction, x, z)));
    } else {
        bearing = load<uint32_t>(frame[kOffset + 12]);
    }
    const int32_t gap = static_cast<int16_t>(bearing - load<uint32_t>(frame[kWanted]));
    const uint32_t gapSize = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
    if (!(gapSize > kMaxGap)) return 0;
    if (load<int8_t>(frame[kStepCount]) == 0) return 0;

    const uint8_t count = load<uint8_t>(frame[kStepCount]);
    int32_t turn;
    if (gap >= 0) {
        store<uint8_t>(frame[kStepCount], count == kStepLast ? kStepFirst : static_cast<uint8_t>(count + 1));
        turn = kTurnStep;
    } else {
        store<uint8_t>(frame[kStepCount], count == kStepFirst ? kStepLast : static_cast<uint8_t>(count - 1));
        turn = -kTurnStep;
    }
    store<uint32_t>(team + kTeamHeading, load<uint32_t>(team + kTeamHeading) + static_cast<uint32_t>(turn));

    store<uint8_t>(frame[kKind], load<uint8_t>(record + kRecordKindByte));
    uint32_t value;
    {
        const PushedWords kindPointer{frame[kKind]};  // stays pushed for the next call
        value = call_game<uint32_t>(kDispatchKind, record, player, load<uint32_t>(record + kRecordDescriptor), 1u);
        const PushedWords resolveArgs{byte_word(frame[kKind]), 1u, frame[kStepCount]};
        call_game<void>(kResolveAction, record, player, frame[kAction], value);
    }
    store<uint8_t>(record + kRecordStepCount, load<uint8_t>(frame[kStepCount]));
    store<uint8_t>(record + kRecordByte82, load<uint8_t>(frame[kByte82]));

    const uint32_t current = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + kPlayerAction)));
    if (action_index(frame[kAction]) == current &&
        (load<uint8_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorFlags) & 0x20) != 0) {
        call_game<void>(kResetOnStateEntry, record, player, 0u);
        return 1;
    }
    const PushedWords applyArgs{1u, 12u, byte_word(frame[kByte82]), byte_word(frame[kStepCount])};
    call_game<void>(kApplyAction, record, player, value, frame[kAction]);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05FF6C, ai_step_turn_to_point, game::player::step_turn_to_point)
