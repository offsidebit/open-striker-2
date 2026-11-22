// Checks keyed on the state code in a player's byte at +0x8A ('=' and '>' are the ones handled here).
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStateCode = 138;           // byte of a player: AI state code
constexpr uint32_t kStateCodeFirst = '=';      // 61
constexpr uint32_t kStateCodeSecond = '>';     // 62
constexpr uint32_t kEntityFlags = 25;          // byte of an entity: bit 0 set when the entity is active
constexpr uint32_t kContextWorld = 8;          // in the context: address of the world record
constexpr uint32_t kWorldOwnerSlot = 224;      // word of the world record: slot of the owner
constexpr uint32_t kSlotIndexOffset = 12;      // signed byte of a player: its slot index
constexpr uint32_t kPlayerSpeed = 1184;        // float of a player
constexpr uint32_t kFirstEntityId = 251;       // ids of the second state code start here, 65 of them
constexpr uint32_t kEntityIdCount = 65;

struct SpeedRange {
    float low;
    float high;
};

// Speed range for the entity ids the second state code knows about (ids 264, 280..315, in groups); every other id
// gets 1..22.
SpeedRange speed_range_for(uint32_t id) {
    constexpr float kOne = 1.0f, kNine = 9.0f, kTen = 10.0f, kFourteen = 14.0f, kSixteen = 16.0f;
    constexpr float kNineteen = 19.0f, kTwenty = 20.0f, kTwentyTwo = 22.0f;
    const uint32_t index = id - kFirstEntityId;
    if (index >= kEntityIdCount) return {kOne, kTwentyTwo};
    switch (id) {
        case 264:
        case 288:
        case 289:
        case 291:
        case 292:
        case 293:
        case 294:
        case 295: return {kOne, kTen};
        case 296:
        case 297:
        case 298:
        case 299:
        case 300:
        case 301:
        case 302: return {kOne, kSixteen};
        case 290:
        case 303:
        case 304:
        case 305:
        case 306:
        case 307:
        case 308: return {kOne, kNineteen};
        case 287: return {kOne, kNine};
        case 281: return {kNine, kSixteen};
        case 285: return {kTen, kFourteen};
        case 280: return {kTen, kTwenty};
        default: return {kOne, kTwentyTwo};  // includes ids 309..315
    }
}

}  // namespace

// For state code '=': 1 when the player's entity is inactive or the world's owner slot is the other player's slot,
// else 0. For '>': 1 when the other player's speed lies in the range its entity id selects (inclusive; a NaN speed
// counts as inside). Any other state code gives 0.
int32_t state_code_check(uint32_t player, uint32_t other, ContextPointer context) {
    const uint32_t code = load<uint8_t>(player + kStateCode);
    if (code == kStateCodeFirst) {
        const uint32_t entity = load<uint32_t>(player);
        if ((load<int8_t>(entity + kEntityFlags) & 1) != 1) return 1;
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        const int32_t slot = load<int8_t>(other + kSlotIndexOffset);
        return load<uint32_t>(world + kWorldOwnerSlot) == static_cast<uint32_t>(slot) ? 1 : 0;
    }
    if (code != kStateCodeSecond) return 0;
    const float speed = load<float>(other + kPlayerSpeed);
    const uint32_t id = load<uint32_t>(load<uint32_t>(player));
    const SpeedRange range = speed_range_for(id);
    if (range.low > speed) return 0;
    if (speed > range.high) return 0;
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06D2E4, ai_state_code_check, game::player::state_code_check)
