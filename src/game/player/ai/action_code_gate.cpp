// Position gate on an AI action code: whether the action an AI record has chosen (+199) may go ahead given where its
// player stands on the pitch, which way he and his team face and what the world record says about the current slot.
// `ai` is the AI record (action code, descriptor, heading word +52, mate id +140); `player` is the player it moves
// (slot +12, group +15, facing +44, position +1136/+1144, team record +0xD00). The context (r14) is the match context.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kMathAngleOffsetPoint = 0x0C109F36;  // math_point_in_front_band(point, base, angle, fr4, fr5, fr6)

// AI record.
constexpr uint32_t kAiDescriptor = 0x00;     // word: descriptor record (type byte +17, id word +0)
constexpr uint32_t kAiHeading = 52;          // word: heading, compared with the team's heading as 16-bit angles
constexpr uint32_t kAiMateId = 140;          // u16: id of the mate entity
constexpr uint32_t kAiActionCode = 199;      // byte: the chosen action code
constexpr uint32_t kDescriptorId = 0x00;     // word of the descriptor record
constexpr uint32_t kDescriptorType = 17;     // byte of the descriptor record (and of the world's +15496 record)

// Player record.
constexpr uint32_t kPlayerSlot = 12;         // s8: slot index
constexpr uint32_t kPlayerGroup = 15;        // s8: group index into the context's +76 table
constexpr uint32_t kPlayerFacing = 44;       // word: facing angle (low 16 bits)
constexpr uint32_t kPlayerX = 1136;          // float: position x
constexpr uint32_t kPlayerZ = 1144;          // float: position z
constexpr uint32_t kPlayerFloat1184 = 1184;  // float: compared with 7 (meaning not established)

// Team record (the player's +0xD00).
constexpr uint32_t kTeamHeading = 132;       // word: a heading; read as 16 bits for the window test
constexpr uint32_t kTeamLinkedPlayer = 220;  // word: index into the context's player table, -2 = none
constexpr int32_t kNoPlayer = -2;

// Match context and the records it points to.
constexpr uint32_t kCtxWorld = 4;            // word: world record
constexpr uint32_t kCtxMatch = 8;            // word: match record
constexpr uint32_t kCtxGroups = 76;          // inline array of group records (by the player's group byte)
constexpr uint32_t kGroupPlayerIndex = 776;  // word of a group record: index into the context's player table
constexpr uint32_t kWorldSelectedSlot = 14504;  // word: the selected slot
constexpr uint32_t kWorldWord14636 = 14636;     // word: non-zero blocks action 127
constexpr uint32_t kWorldFlag14680 = 14680;     // s8: a world flag (1 blocks 63/109, non-zero lets 65/124/127 pass)
constexpr uint32_t kWorldRecord15496 = 15496;   // word: a record whose type byte +17 action 76 needs to be 39
constexpr uint32_t kMatchSlot = 204;            // word of the match record: a slot index

// Action codes the gate knows.
constexpr uint8_t kActionSlotA = 63, kActionSlotB = 109;       // pass unless the player is in the selected slot
constexpr uint8_t kActionField = 64;                           // the open-field variant of the 64/66/67 group
constexpr uint8_t kActionFieldB = 66, kActionFieldC = 67;
constexpr uint8_t kActionCentreA = 68, kActionCentreB = 69;
constexpr uint8_t kActionIdGate = 65;
constexpr uint8_t kActionFreeA = 74, kActionFreeB = 75;        // always pass
constexpr uint8_t kActionAngled = 76;
constexpr uint8_t kActionRun = 123;
constexpr uint8_t kActionDirected = 124;
constexpr uint8_t kActionWorldFlag = 127;

constexpr uint8_t kDescriptorTypeId = 1;     // descriptor type whose mate id is checked instead of the descriptor id
constexpr uint8_t kRecordType39 = 39;
constexpr int8_t kFlagSet = 1;
constexpr uint32_t kSpecialIdA = 385, kSpecialIdB = 386, kSpecialIdC = 390, kSpecialIdD = 391;

// Distances on the pitch (metres) and angles (1/65536 turn).
constexpr float kScanPositionLimit = 2.5f;
constexpr float kScanPlayerLimit = 1.5f;
constexpr float kFieldHalfLength = 37.5f;
constexpr float kFieldHalfWidth = 0x1.419998p+4f;  // game value 20.0999985
constexpr float kCentralBandZ = 0x1.d47aep+2f;     // game value 7.31999969
constexpr float kMinDistanceSquared = 4.0f;        // the target must be more than 2 m away
constexpr float kFloat1184Limit = 7.0f;
constexpr float kOffsetScale = 0x1.333332p-2f;     // game value 0.299999982
constexpr float kOffsetLimit = 1.5f;
constexpr int32_t kHeadingWindow = 10922;          // 1/6 turn
constexpr int32_t kQuarterTurn = 16383;

// Frame of the original: r11..r13, fr14, fr15 and pr (24 bytes) plus 20 bytes of locals.
constexpr uint32_t kFrameBytes = 44;
constexpr uint32_t kLocalTargetPoint = 4;    // x, z of the point handed to the offset routine
constexpr uint32_t kLocalOwnPoint = 12;      // x, z of the player
constexpr uint32_t kLocalStaleWord = 16;     // never written on the direction path (see below)

bool is_special_id(uint32_t id) {
    return id == kSpecialIdA || id == kSpecialIdB || id == kSpecialIdC || id == kSpecialIdD;
}

// The 16-bit difference a - b, as its magnitude in 16 bits.
uint16_t angle_magnitude(int32_t difference) {
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

}  // namespace

// Returns 1 when the AI's action code (+199) may go ahead, 0 when the player's position or the world state rules it
// out. Several codes share checks and run on into the next group's checks as the original's switch does:
// 64/66/67 (open field) -> 68/69 (central band) -> 124 (direction to the target) -> 65 (descriptor ids).
int32_t action_code_position_gate(uint32_t ai, uint32_t player, uint32_t fallbackTarget, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
    const auto world = [&] { return context_word(context, kCtxWorld); };
    const auto action_code = [&] { return load<uint8_t>(ai + kAiActionCode); };
    const auto player_slot = [&] { return static_cast<uint32_t>(load<int8_t>(player + kPlayerSlot)); };
    const auto players_near = [&] {
        return call_game<int32_t>(refs::kScanZone, player, kScanPositionLimit, kScanPlayerLimit) != 0;
    };

    switch (action_code()) {
        case kActionSlotA:
        case kActionSlotB:
            if (load<uint32_t>(world() + kWorldSelectedSlot) == player_slot()) return 0;
            return load<int8_t>(world() + kWorldFlag14680) == kFlagSet ? 0 : 1;

        case kActionField:
        case kActionFieldB:
        case kActionFieldC:
            if (players_near()) return 0;
            // Inside the field, the AI's heading must stay within 1/6 turn of the team's.
            if (kFieldHalfLength > std::fabs(load<float>(player + kPlayerX)) &&
                kFieldHalfWidth > std::fabs(load<float>(player + kPlayerZ))) {
                const int32_t difference =
                    static_cast<int16_t>(load<int16_t>(team + kTeamHeading) - load<uint32_t>(ai + kAiHeading));
                if (angle_magnitude(difference) > kHeadingWindow) return 0;
            }
            // The code is read again: 64 passes here, 66 and 67 go on to the central band checks (and so scan the
            // players a second time).
            if (action_code() == kActionField) return 1;
            [[fallthrough]];

        case kActionCentreA:
        case kActionCentreB:
            if (players_near()) return 0;
            if (std::fabs(load<float>(player + kPlayerZ)) > kCentralBandZ) return 0;
            [[fallthrough]];

        case kActionDirected: {
            // Target: the team's linked player, or the caller's fallback.
            const int32_t linked = load<int32_t>(team + kTeamLinkedPlayer);
            const uint32_t target = linked == kNoPlayer
                                        ? fallbackTarget
                                        : load<uint32_t>(context.address + kCtxPlayers + 4 * linked);
            const float dx = load<float>(target + kPlayerX) - load<float>(player + kPlayerX);
            const float dz = load<float>(target + kPlayerZ) - load<float>(player + kPlayerZ);
            // The original builds a 3-vector (dx, dz, -1) and runs an inlined direction helper on it that takes the
            // angle routine's answer only when the third component is negative; otherwise it would use a frame word
            // it never wrote. The component is always -1, so that branch is dead, but it is kept as written.
            const float third = -1.0f;
            const auto heading = [&]() -> uint32_t {
                if (0.0f > third) {
                    const uint32_t angleRoutine = load<uint32_t>(context.address);
                    // The original adds -0.0 to both components on the way in (no change to the values).
                    return static_cast<uint16_t>(call_game<int32_t>(angleRoutine, dx + -0.0f, dz + -0.0f));
                }
                return load<uint32_t>(frame[kLocalStaleWord]);
            };
            const auto facing = [&] { return load<uint32_t>(player + kPlayerFacing); };

            if (load<uint32_t>(context_word(context, kCtxMatch) + kMatchSlot) == player_slot()) {
                // The inlined absolute value evaluates its argument twice: the heading is asked for once for the
                // sign and once more for the value.
                const int32_t first = static_cast<int16_t>(heading() - facing());
                const int32_t magnitude = first >= 0 ? static_cast<int16_t>(heading() - facing())
                                                     : -static_cast<int16_t>(heading() - facing());
                if (static_cast<uint16_t>(magnitude) <= kQuarterTurn) {
                    // Facing the target: it must be more than 2 m away.
                    float distanceSquared;
                    if (0.0f > third) {
                        const float dzSquared = dz * dz;
                        distanceSquared = dx * dx + dzSquared;
                    } else {
                        distanceSquared = third * third;
                    }
                    if (!(distanceSquared > kMinDistanceSquared)) return 0;
                }
            }
            if (action_code() != kActionDirected) return 1;
            [[fallthrough]];
        }

        case kActionIdGate: {
            if (load<int8_t>(world() + kWorldFlag14680) != 0) return 1;
            if (load<uint8_t>(load<uint32_t>(ai + kAiDescriptor) + kDescriptorType) == kDescriptorTypeId) {
                return is_special_id(load<uint16_t>(ai + kAiMateId)) ? 0 : 1;
            }
            if (!is_special_id(load<uint32_t>(load<uint32_t>(ai + kAiDescriptor) + kDescriptorId))) return 1;
            return load<float>(player + kPlayerFloat1184) > kFloat1184Limit ? 0 : 1;
        }

        case kActionAngled: {
            if (action_code() != kActionAngled) return 1;
            if (load<uint8_t>(load<uint32_t>(world() + kWorldRecord15496) + kDescriptorType) != kRecordType39) return 1;
            const int32_t group = load<int8_t>(player + kPlayerGroup);
            const uint32_t groupRecord = load<uint32_t>(context.address + kCtxGroups + 4 * group);
            const uint32_t partnerIndex = load<uint32_t>(groupRecord + kGroupPlayerIndex);
            const uint32_t partner = load<uint32_t>(context.address + kCtxPlayers + 4 * partnerIndex);
            store<float>(frame[kLocalOwnPoint], load<float>(player + kPlayerX));
            store<float>(frame[kLocalOwnPoint + 4], load<float>(player + kPlayerZ));
            store<float>(frame[kLocalTargetPoint], load<float>(partner + kPlayerX));
            store<float>(frame[kLocalTargetPoint + 4], load<float>(partner + kPlayerZ));
            const int32_t result =
                call_game<int32_t>(kMathAngleOffsetPoint, frame[kLocalTargetPoint], frame[kLocalOwnPoint],
                                   load<uint32_t>(team + kTeamHeading), kOffsetScale, kOffsetLimit, kOffsetLimit);
            return result == 1 ? 0 : 1;
        }

        case kActionRun:
            return load<uint32_t>(world() + kWorldSelectedSlot) == player_slot() ? 0 : 1;

        case kActionWorldFlag:
            if (load<uint32_t>(world() + kWorldWord14636) != 0) return 0;
            return load<int8_t>(world() + kWorldFlag14680) != 0 ? 1 : 0;

        case kActionFreeA:
        case kActionFreeB:
        default:
            return 1;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05C260, ai_action_code_position_gate, game::player::action_code_position_gate)
