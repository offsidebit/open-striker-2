// The gate in front of the AI's action-candidate list (sub_0c0ae0ea): a player only gets a list when his team and AI
// record are in the right modes, the point he is heading for (the ball, his own position, or a point on the event
// track 13 frames ahead) lies in his team's slot 2 area, and his facing is inside the allowed arc. The context (r14)
// is the match context. Field meanings beyond what the code shows are not established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotCodeIsTwo = 0x0C0B10BE;     // ai_slot_code_is_two(team index, x, z)
constexpr uint32_t kEntryTimeFloat = 0x0C068698;    // ai_entry_time_float(block, player) -> float
constexpr uint32_t kTrackPos = 0x0C071DB2;          // match_track_pos(world, frame, &x, &z) -> non-zero when found
constexpr uint32_t kCopyContextPoint = 0x0C068958;  // ai_copy_context_point(out, block, player, 2)
constexpr uint32_t kAngleInsideArc = 0x0C102404;    // player_angle_inside_arc(team, angle, value, degrees)
constexpr uint32_t kBuildActionList = 0x0C0AE0EA;   // ai_build_action_candidates(out, player, parameter)

// Fields of the match context and the records it points to.
constexpr uint32_t kContextWorld = 4;       // word: world record
constexpr uint32_t kContextState = 8;       // word: match state record; its word +60 is a player number
constexpr uint32_t kContextStates = 56;     // word: table of state descriptors indexed by a player's state code
constexpr uint32_t kContextTeams = 76;      // words: team records indexed by a player's s8 at +14
constexpr uint32_t kStateNumber = 60;
constexpr uint32_t kWorldBall = 14488;      // word: ball record (x +8, z +16)
constexpr uint32_t kWorldOwner = 14504;     // word: number of the ball owner
constexpr uint32_t kWorldOutFlag = 14680;   // s8: 1 = ball out of play
constexpr uint32_t kWorldPending = 15504;   // s8
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kDescriptorKind = 17;    // u8 in a state descriptor: 30 excludes the player
constexpr uint32_t kTeamBusy = 192;         // s8 in a team record

// Fields of a player record and of his AI record (+0xD00).
constexpr uint32_t kPlayerNumber = 12;      // s8
constexpr uint32_t kPlayerTeamIndex = 14;   // s8
constexpr uint32_t kPlayerState = 68;       // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kAiMode = 24;            // s8: must be 2
constexpr uint32_t kAiHeading = 52;         // word
constexpr uint32_t kAiAimHeading = 244;     // s16
constexpr uint32_t kAiBlock = 628;          // sub-record handed to the entry lookups
constexpr uint32_t kAiLocked = 677;         // s8: 1 excludes the player
constexpr uint32_t kAiArcAngle = 680;       // word
constexpr uint32_t kAiSubMode = 825;        // s8: must be 2

// Fields of the output record.
constexpr uint32_t kOutReady = 272, kOutReadyCopy = 276;   // words

}  // namespace

// ai_action_list_gate @0C0ADF18: clears out +272, then returns 0 unless the team is not busy, the AI modes (+24, +825) are 2,
// the AI is not locked, the state descriptor's kind is not 30 and the ball is in play. The point tested against the
// team's slot-2 area is the ball (when the state's number is the player's), else his position; when that fails, the
// event-track point 13 frames past the block's entry time, or (no track point) the context point. Passing that, the
// AI's aim must be within 18431 of its heading and player_angle_inside_arc must be false for an arc of -45 degrees
// (-23 when the player owns the ball and nothing is pending). Then the list is built and +272/+276 become 1; returns 1.
int32_t ai_action_list_gate(uint32_t out, uint32_t player, uint32_t parameter, ContextPointer context) {
    constexpr uint8_t kModeReady = 2;
    constexpr int8_t kLocked = 1, kOutOfPlay = 1;
    constexpr uint8_t kKindExcluded = 30;
    constexpr float kTrackLead = 13.0f;
    constexpr uint32_t kCopyMode = 2;
    constexpr int32_t kMaxAimOffset = 18431;
    constexpr uint8_t kArcOwner = 23, kArcDefault = 45;

    // Five saved registers, a saved float, the return address and five locals: the track point (+0, +4), the
    // parameter (+8) and the context point (+12, +16).
    GuestFrame frame(48);
    store<uint32_t>(frame[8], parameter);
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const uint32_t ai = Player(player).team();
    const int32_t state_code = load<int16_t>(player + kPlayerState);
    const uint32_t descriptor =
        load<uint32_t>(load<uint32_t>(context.address + kContextStates) + 4 * static_cast<uint32_t>(state_code));
    const int8_t sub_mode = load<int8_t>(ai + kAiSubMode);
    const int8_t mode = load<int8_t>(ai + kAiMode);
    const auto number = [&]() {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    };
    uint8_t arc = kArcDefault;
    if (load<uint32_t>(world + kWorldOwner) == number() && load<int8_t>(world + kWorldPending) == 0) arc = kArcOwner;
    const int32_t team_index = load<int8_t>(player + kPlayerTeamIndex);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));

    store<uint32_t>(out + kOutReady, 0);
    if (load<int8_t>(team + kTeamBusy) != 0) return 0;
    if (static_cast<uint8_t>(mode) != kModeReady) return 0;
    if (static_cast<uint8_t>(sub_mode) != kModeReady) return 0;
    if (load<int8_t>(ai + kAiLocked) == kLocked) return 0;
    if (load<uint8_t>(descriptor + kDescriptorKind) == kKindExcluded) return 0;
    if (load<int8_t>(load<uint32_t>(context.address + kContextWorld) + kWorldOutFlag) == kOutOfPlay) return 0;

    const auto slot_two = [&](float x, float z) {
        const int32_t index = load<int8_t>(player + kPlayerTeamIndex);
        return call_game<int32_t>(kSlotCodeIsTwo, static_cast<uint32_t>(index), x, z) != 0;
    };
    const auto state_number = [&]() {
        return load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateNumber);
    };
    // Whether the ball (when the state's number is the player's) or else the player's own position is in the area.
    // The state's number is read again after the ball test, as the original does.
    const bool in_area = [&]() {
        if (state_number() == number()) {
            const uint32_t world_now = load<uint32_t>(context.address + kContextWorld);
            const float ball_z = load<float>(load<uint32_t>(world_now + kWorldBall) + kBallZ);
            const float ball_x = load<float>(load<uint32_t>(world_now + kWorldBall) + kBallX);
            if (!slot_two(ball_x, ball_z)) return false;
        }
        if (state_number() == number()) return true;
        return slot_two(load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    }();
    if (!in_area) {
        const float entry_time = call_game<float>(kEntryTimeFloat, ai + kAiBlock, player);
        const float lead = entry_time + kTrackLead;
        const uint32_t frame_index = op_ftrc(lead);
        if (call_game<int32_t>(kTrackPos, load<uint32_t>(context.address + kContextWorld), frame_index, frame[0],
                               frame[4]) != 0) {
            if (!slot_two(load<float>(frame[0]), load<float>(frame[4]))) return 0;
        } else {
            call_game<void>(kCopyContextPoint, frame[12], ai + kAiBlock, player, kCopyMode);
            if (!slot_two(load<float>(frame[12]), load<float>(frame[16]))) return 0;
        }
    }

    const uint32_t aim = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ai + kAiAimHeading)));
    const int32_t aim_offset = static_cast<int16_t>(aim - load<uint32_t>(ai + kAiHeading));
    const uint32_t magnitude = static_cast<uint32_t>(aim_offset >= 0 ? aim_offset : -aim_offset) & 0xFFFF;
    if (static_cast<int32_t>(magnitude) > kMaxAimOffset) return 0;
    const float degrees = static_cast<float>(-static_cast<int32_t>(arc));
    if (call_game<int32_t>(kAngleInsideArc, team, load<uint32_t>(ai + kAiArcAngle), load<float>(player + kPlayerZ),
                           degrees) != 0)
        return 0;

    call_game<void>(kBuildActionList, out, player, load<uint32_t>(frame[8]));
    store<uint32_t>(out + kOutReady, 1);
    store<uint32_t>(out + kOutReadyCopy, 1);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0ADF18, ai_action_list_gate, game::player::ai_action_list_gate)
