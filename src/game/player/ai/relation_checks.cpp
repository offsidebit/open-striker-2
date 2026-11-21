// Pair checks between two players that look up per-slot tables of the world context.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotIndexOffset = 12;           // signed byte of a player: its slot index
constexpr uint32_t kActiveFlag = 13;                // byte of a player: zero when the player is not in play
constexpr uint32_t kPartnerSlot = 15;               // signed byte of a player: slot of the player it is paired with
constexpr uint32_t kPlayerEntityId = 68;            // halfword of a player: index into the context's entity table
constexpr uint32_t kPlayerMateId = 140;             // halfword of a player: index of its mate in that table
constexpr uint32_t kOwnerOffset = 0xD00;            // word of a player: the record it points to (3328)
constexpr uint32_t kContextWorld = 8;               // in the context: address of the world record
constexpr uint32_t kContextEntityTable = 56;        // in the context: words indexed by entity id
constexpr uint32_t kContextSlotRecords = 76;        // in the context: words indexed by slot
constexpr uint32_t kContextIndexRecords = 196;      // in the context: words indexed by a slot record's index
constexpr uint32_t kWorldCurrentSlot = 60;          // word of the world record: slot that is currently special
constexpr uint32_t kWorldMode = 212;                // word of the world record: 1 = normal mode
constexpr uint32_t kSlotRecordIndex = 776;          // word of a slot record: index into the second table
constexpr uint32_t kOwnerEntityId = 768;            // halfword of an owner record: entity index
constexpr uint32_t kEntityRole = 16;                // byte of an entity: role code (2 is the one that counts)
constexpr uint32_t kEntityRank = 18;                // byte of an entity: index into the rank table
constexpr uint32_t kRankTable = 0x0C12BDF4;         // words indexed by the rank byte
constexpr uint32_t kRoleCounted = 2;

constexpr uint32_t kOwnerTypeByte = 766;            // byte of an owner record: row index into the type table
constexpr uint32_t kTypeRows = 0x0C12BF10;          // 4-byte rows indexed by that byte (see init_from_entry)
constexpr uint32_t kTypeRowFlags = 3;               // byte of a row: bits 0x10 and 0x08 mark the types that matter
constexpr uint32_t kTypeFlagMask = 0x18;
constexpr uint32_t kOwnerKind = 960;                // word of an owner record: kind code (16 is special)
constexpr uint32_t kOwnerKindSpecial = 16;
constexpr uint32_t kOwnerReach = 956;               // float of an owner record
constexpr uint32_t kPlayerLimit = 1184;             // float of a player
constexpr uint32_t kPlayerRate = 1192;              // float of a player
constexpr uint32_t kContextPairTable = 40;          // in the context: record the pair lookup searches
constexpr uint32_t kSpecialEntityId = 510;          // entity id that gets its own mask
constexpr float kReachFactor = 3.0f;
constexpr uint32_t kMaskDefault = 0x19800;          // lookup masks (bit sets over pair kinds)
constexpr uint32_t kMaskSpecialId = 0x1FE00;
constexpr uint32_t kMaskSpecialKind = 0x1E000;
constexpr uint32_t kMaskOrdinaryKind = 0x1E00;
constexpr uint32_t kMaskSelf = 0x11000;

}  // namespace

// Decides whether the pairing of two players is acceptable. Returns 0 when the second player is out of play, is the
// world's current slot, or when the first pair of entities ranks above the second (or the first ranks lower once
// tied, the second pair being compared in turn); returns 1 in the other cases, including every case where an entity
// does not have the counted role.
int32_t side_relation_check(uint32_t first, uint32_t second, ContextPointer context) {
    if (load<int8_t>(second + kActiveFlag) == 0) return 0;
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    if (load<uint32_t>(world + kWorldCurrentSlot) == static_cast<uint32_t>(load<int8_t>(second + kSlotIndexOffset))) {
        return 0;
    }
    if (load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldMode) != 1) return 1;

    const uint32_t partner = static_cast<uint32_t>(load<int8_t>(second + kPartnerSlot));
    const uint32_t slotRecord = load<uint32_t>(context.address + kContextSlotRecords + 4 * partner);
    const uint32_t indexRecord = load<uint32_t>(context.address + kContextIndexRecords +
                                                4 * load<uint32_t>(slotRecord + kSlotRecordIndex));
    const uint32_t pairOwner = load<uint32_t>(indexRecord + kOwnerOffset);
    const uint32_t table = load<uint32_t>(context.address + kContextEntityTable);
    const auto entityAt = [table](int32_t id) { return load<uint32_t>(table + 4 * static_cast<uint32_t>(id)); };
    const uint32_t secondEntity = entityAt(load<int16_t>(second + kPlayerEntityId));
    const uint32_t firstMate = entityAt(load<uint16_t>(first + kPlayerMateId));
    const uint32_t indexEntity = entityAt(load<int16_t>(indexRecord + kPlayerEntityId));
    const uint32_t ownerEntity = entityAt(load<uint16_t>(pairOwner + kOwnerEntityId));

    if (load<uint8_t>(secondEntity + kEntityRole) != kRoleCounted) return 1;
    if (load<uint8_t>(indexEntity + kEntityRole) != kRoleCounted) return 1;

    const int32_t rankSecond = load<int32_t>(kRankTable + 4 * load<uint8_t>(secondEntity + kEntityRank));
    const int32_t rankIndex = load<int32_t>(kRankTable + 4 * load<uint8_t>(indexEntity + kEntityRank));
    if (rankSecond > rankIndex) return 0;
    if (rankSecond != rankIndex) return 1;

    const int32_t rankMate = load<int32_t>(kRankTable + 4 * load<uint8_t>(firstMate + kEntityRank));
    const int32_t rankOwner = load<int32_t>(kRankTable + 4 * load<uint8_t>(ownerEntity + kEntityRank));
    return rankMate > rankOwner ? 0 : 1;
}

// Two pair lookups on the slots of both players (the mask for the first depends on the second player's owner record,
// its entity id and its reach against its limit); returns 1 when both found something. Independently stores 1
// through `outFlag` when the first player's slot is found with the self mask, else 0.
int32_t pair_mask_check(uint32_t first, uint32_t second, uint32_t outFlag, ContextPointer context) {
    GuestFrame frame(32);  // six saved registers, return address and one local word
    store<uint32_t>(frame[0], outFlag);
    const uint32_t owner = load<uint32_t>(second + kOwnerOffset);
    const uint32_t row = kTypeRows + 4 * load<uint8_t>(owner + kOwnerTypeByte);
    const float limit = load<float>(second + kPlayerLimit);
    float reach = load<float>(owner + kOwnerReach);
    const float rate = load<float>(second + kPlayerRate);
    const int32_t entityId = load<int16_t>(first + kPlayerEntityId);
    const uint32_t kind = load<uint32_t>(load<uint32_t>(first + kOwnerOffset) + kOwnerKind);
    uint32_t found = 0;
    const uint32_t firstMask = kind == kOwnerKindSpecial ? kMaskSpecialKind : kMaskOrdinaryKind;

    const uint8_t rowFlags = load<uint8_t>(row + kTypeRowFlags);
    uint32_t secondMask = 0;
    bool useIdMask = true;
    if ((rowFlags & kTypeFlagMask) != 0) {
        reach = kReachFactor * rate + reach;
        if (reach > limit) useIdMask = false;
    }
    if (useIdMask) secondMask = entityId == kSpecialEntityId ? kMaskSpecialId : kMaskDefault;

    if (call_game<uint32_t>(refs::kPairGetField, load<uint32_t>(context.address + kContextPairTable),
                            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(second + kSlotIndexOffset))),
                            secondMask) != 0) {
        if (call_game<uint32_t>(refs::kPairGetField, load<uint32_t>(context.address + kContextPairTable),
                                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(first + kSlotIndexOffset))),
                                firstMask) != 0) {
            found = 1;
        }
    }
    const uint32_t selfFound = call_game<uint32_t>(
        refs::kPairGetField, load<uint32_t>(context.address + kContextPairTable),
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(first + kSlotIndexOffset))), kMaskSelf);
    store<uint32_t>(load<uint32_t>(frame[0]), selfFound != 0 ? 1 : 0);
    return static_cast<int32_t>(found);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C067A48, ai_side_relation_check, game::player::side_relation_check)
VS2_GAME_FUNCTION(0x0C0653D4, ai_pair_mask_check, game::player::pair_mask_check)
