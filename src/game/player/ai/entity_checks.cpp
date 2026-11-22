// Leaf checks on the entity a player drives and on the records the world context links it to.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntityOffset = 0x00;            // word of a player: the entity record it drives
constexpr uint32_t kSlotIndexOffset = 12;           // signed byte of a player: its slot index
constexpr uint32_t kPlayerMateId = 140;             // halfword of a player: index of its mate in the entity table
constexpr uint32_t kPlayerEntityId = 68;            // halfword of a player: index of its entity in the entity table
constexpr uint32_t kPlayerAction = 199;             // byte of a player: action code
constexpr uint32_t kPlayerFacing = 44;              // word of a player: facing angle (low 16 bits)
constexpr uint32_t kPlayerSpeedX = 1136;            // float of a player
constexpr uint32_t kPlayerSpeedZ = 1144;            // float of a player
constexpr uint32_t kOwnerOffset = 0xD00;            // word of a player: the record it points to (3328)
constexpr uint32_t kEntityTypeOffset = 17;          // byte of an entity: type code
constexpr uint32_t kContextWorld = 4;               // in the context: address of the world record
constexpr uint32_t kContextEntityTable = 56;        // in the context: words indexed by entity id
constexpr uint32_t kWorldSelectedSlot = 14504;      // word of the world record: the selected slot
constexpr uint32_t kTypeFirst = 1;            // entity type codes tested
constexpr uint32_t kTypeSecond = 17;
constexpr uint32_t kActionRun = 123;                // action codes
constexpr uint32_t kActionSelected = 64;
constexpr float kRunSpeedXLimit = 42.5f;
constexpr float kRunSpeedZLimit = 0x1.3E6664p+3f;   // game value 9.94999886

constexpr uint32_t kContextIndexRecords = 196;      // in the context: words indexed by a slot index
constexpr uint32_t kContextWorldRecord = 8;         // in the context: address of the world record
constexpr uint32_t kWorldLinkedSlot = 224;          // word of the world record: linked slot, -2 = none
constexpr uint32_t kPairOffset = 628;               // offset of the pair sub-record in an owner record
constexpr uint32_t kPairModeA = 113;                // byte of the pair sub-record: 1 selects the first form
constexpr uint32_t kPairModeB = 112;                // byte of the pair sub-record: 1 selects the second form
constexpr uint32_t kPairFlipByte = 221;             // byte of the pair sub-record: non-zero flips the sign
constexpr uint32_t kPairSecond = 4;                 // word of the pair sub-record: second entity
constexpr uint32_t kPairAngleBase = 52;             // word of the pair sub-record: base angle of the second form
constexpr uint32_t kEntityActiveByte = 24;          // byte of an entity: 1 when active
constexpr uint32_t kEntityAngleStep = 136;          // word of an entity: angle step
constexpr uint32_t kLinkedAngleBase = 44;           // word of a linked record: base angle of the first form
constexpr uint32_t kLinkedFlags = 24;               // word of a linked record: bit 1 flips the sign of the step
constexpr int32_t kNoLink = -2;
constexpr int32_t kAngleWindow = 28671;             // largest angle difference that still counts (7/16 turn)

// Angle difference as the game computes it: the 16-bit target minus the player's facing, as a signed 16-bit value;
// returns whether its magnitude (taken as 16 bits) stays within the window.
bool angle_in_window(uint32_t target, uint32_t facing) {
    const int32_t difference = static_cast<int16_t>((target & 0xFFFF) - facing);
    const int32_t magnitude = difference >= 0 ? difference : -difference;
    return static_cast<int32_t>(static_cast<uint32_t>(magnitude) & 0xFFFF) <= kAngleWindow;
}

}  // namespace

// 1 when the player's entity has type 1 and its mate has type 17, the action is 123 and the speeds of
// `speedSource` are in range (|x speed| above 42.5, |z speed| below about 9.95). Otherwise the action code decides:
// action 64 passes when the world's selected slot is not `speedSource`'s slot, the actions 62, 66..70, 110 and 124
// never pass, anything else
// passes. What the zone is has not been established.
int32_t zone_action_check(uint32_t player, uint32_t speedSource, ContextPointer context) {
    const uint32_t entityTable = load<uint32_t>(context.address + kContextEntityTable);
    const uint32_t mate = load<uint32_t>(entityTable + 4 * load<uint16_t>(player + kPlayerMateId));
    const uint32_t entity = load<uint32_t>(player + kEntityOffset);
    if (load<uint8_t>(entity + kEntityTypeOffset) == kTypeFirst &&
        load<uint8_t>(mate + kEntityTypeOffset) == kTypeSecond) {
        if (load<uint8_t>(player + kPlayerAction) != kActionRun) return 0;
        if (!(std::fabs(load<float>(speedSource + kPlayerSpeedX)) > kRunSpeedXLimit)) return 0;
        return kRunSpeedZLimit > std::fabs(load<float>(speedSource + kPlayerSpeedZ)) ? 1 : 0;
    }
    switch (load<uint8_t>(player + kPlayerAction)) {
        case kActionSelected: {
            const uint32_t world = load<uint32_t>(context.address + kContextWorld);
            const int32_t slot = load<int8_t>(speedSource + kSlotIndexOffset);
            return load<uint32_t>(world + kWorldSelectedSlot) != static_cast<uint32_t>(slot) ? 1 : 0;
        }
        case 68:
        case 69:
        case 66:
        case 67:
        case 62:
        case 124:
        case 110:
        case 70: return 0;
        default: return 1;
    }
}

// Checks the slot linked by the world record (word +224, -2 = none): when it is another player's slot and the
// pair sub-record of its owner has the first form (byte +113 = 1) or the second (byte +112 = 1), tests whether the
// facing of `player` is far (more than 28671 units) from the linked facing offset by the entity's angle step.
// Returns 1 when it is, else 0.
int32_t linked_facing_check(uint32_t player, ContextPointer context) {
    const uint32_t world = load<uint32_t>(context.address + kContextWorldRecord);
    const int32_t link = load<int32_t>(world + kWorldLinkedSlot);
    if (link == kNoLink) return 0;
    if (static_cast<uint32_t>(load<int8_t>(player + kSlotIndexOffset)) == static_cast<uint32_t>(link)) return 0;

    const uint32_t linked = load<uint32_t>(context.address + kContextIndexRecords + 4 * static_cast<uint32_t>(link));
    const uint32_t pair = load<uint32_t>(linked + kOwnerOffset) + kPairOffset;
    if (load<int8_t>(pair + kPairModeA) == 1) {
        const uint32_t entity = load<uint32_t>(pair);
        if (load<uint8_t>(entity + kEntityActiveByte) != 1) return 0;
        const uint32_t flags = load<uint32_t>(linked + kLinkedFlags) >> 1;
        const uint32_t base = load<uint32_t>(linked + kLinkedAngleBase);
        const uint32_t step = load<uint32_t>(entity + kEntityAngleStep);
        const uint32_t angle = base + ((flags & 1) == 0 ? step : 0u - step);
        return angle_in_window(angle, load<uint32_t>(player + kPlayerFacing)) ? 0 : 1;
    }
    if (load<int8_t>(pair + kPairModeB) != 1) return 0;
    const uint32_t second = load<uint32_t>(pair + kPairSecond);
    if (second == 0) return 0;
    if (load<uint8_t>(second + kEntityActiveByte) != 1) return 0;
    const uint32_t step = load<uint32_t>(second + kEntityAngleStep);
    const bool flipped = load<int8_t>(pair + kPairFlipByte) != 0;
    const uint32_t angle = load<uint32_t>(pair + kPairAngleBase) + (flipped ? 0u - step : step);
    return angle_in_window(angle, load<uint32_t>(player + kPlayerFacing)) ? 0 : 1;
}

// Range value for players whose entity has type 9 and an id in 352..358: writes the amount by which the player's speed
// fell short of the id's limit to `outShortfall` (-1 when the check does not apply, 0 once the limit is reached).
// Returns 1 when the limit is reached, else 0.
int32_t speed_limit_shortfall(uint32_t player, uint32_t outShortfall, ContextPointer context) {
    constexpr uint32_t kTypeWithLimits = 9;
    constexpr uint32_t kFirstId = 352;
    const uint32_t id = load<uint16_t>(player + kPlayerEntityId);
    const uint32_t entity = load<uint32_t>(load<uint32_t>(context.address + kContextEntityTable) + 4 * id);
    const float speed = load<float>(player + 1184);
    store<float>(outShortfall, -1.0f);
    if (load<uint8_t>(entity + kEntityTypeOffset) != kTypeWithLimits) return 0;

    constexpr float kLimitLow = 30.0f, kLimitHigh = 34.0f;
    constexpr float kLimitIdA = 28.0f, kLimitIdB = 32.0f, kLimitIdC = 33.0f;
    float limit;
    switch (id - kFirstId) {
        case 0: limit = kLimitIdA; break;                       // 352
        case 1:
        case 3: limit = kLimitHigh; break;              // 353, 355
        case 2:
        case 6: limit = kLimitLow; break;               // 354, 358
        case 4: limit = kLimitIdB; break;                       // 356
        case 5: limit = kLimitIdC; break;                       // 357
        default: return 0;
    }
    if (limit > speed) {
        store<float>(outShortfall, speed - limit);
        return 0;
    }
    store<float>(outShortfall, 0.0f);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05C6E2, ai_zone_action_check, game::player::zone_action_check)
VS2_GAME_FUNCTION(0x0C064864, ai_linked_facing_check, game::player::linked_facing_check)
VS2_GAME_FUNCTION(0x0C06821A, ai_speed_limit_shortfall, game::player::speed_limit_shortfall)
