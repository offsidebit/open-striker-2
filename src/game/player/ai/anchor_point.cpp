// Placement of the context's +296 record at an object's anchor offset turned by a heading. An object record (an
// entry of the context's object table, or the entity a player's descriptor word names) carries two anchor offsets,
// (x, z) pairs at +32 and +40, and from +48 a table of 12-byte (x, y, z) offsets indexed by a kind byte. The turned
// point is (cos * ax + az * sin, az * cos - ax * sin) for the heading's sine and cosine, plus a base position.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextPlaced = 296;   // word: the record that is placed
constexpr uint32_t kContextObjects = 56;   // word: table of object pointers
constexpr uint32_t kObjectAnchorA = 32;    // (x, z) floats used when the selector byte is 1
constexpr uint32_t kObjectAnchorB = 40;    // (x, z) floats otherwise
constexpr uint32_t kObjectKindOffsets = 48;  // 12-byte (x, y, z) float offsets, one per kind
constexpr uint32_t kKindOffsetSize = 12;
constexpr uint32_t kPlacedX = 1136, kPlacedZ = 1144;  // floats
constexpr uint32_t kFlagMirror = 2;        // flag bit: mirror the anchor's x

// Player record.
constexpr uint32_t kPlayerEntity = 0;          // word: the entity record of the player's descriptor
constexpr uint32_t kPlayerKind = 17;           // signed byte: kind, index into an object's kind offsets
constexpr uint32_t kPlayerFlags = 24;          // word: bit 1 mirrors the anchor's x
constexpr uint32_t kPlayerHeading = 44;        // word: heading, low 16 bits
constexpr uint32_t kPlayerObject = 68;         // s16: index into the context's object table
constexpr uint32_t kPlayerStatus = 83;         // byte: bit 2 selects a fixed result in kind_height_difference
constexpr uint32_t kPlayerReferenceX = 128, kPlayerReferenceZ = 136;  // floats: point the anchor is taken from
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position
constexpr uint32_t kPlayerTeam = 0xD00;        // word: team record
constexpr uint32_t kTeamKind = 624;            // byte: the kind the team compares its players with

// The turned anchor written to the placed record, then moved by (dx, dz) read back from it.
void place_turned(uint32_t placed, float ax, float az, const math::SineCosine& unit, float dx, float dz) {
    const float x = unit.cos * ax + az * unit.sin;
    const float z = az * unit.cos - ax * unit.sin;
    store<float>(placed + kPlacedX, x);
    store<float>(placed + kPlacedZ, z);
    store<float>(placed + kPlacedX, load<float>(placed + kPlacedX) + dx);
    store<float>(placed + kPlacedZ, load<float>(placed + kPlacedZ) + dz);
}

uint32_t object_record(uint32_t ctx, int32_t index) {
    return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * static_cast<uint32_t>(index));
}

uint32_t kind_offset(uint32_t record, int32_t kind) {
    return record + kObjectKindOffsets + kKindOffsetSize * static_cast<uint32_t>(kind);
}

}  // namespace

// ai_kind_height_difference: the height (y) of the team's kind offset minus that of the player's own kind, in the entity record
// `holder` names. 1.5 when status bit 2 of the player is set, 0 when the two kinds are equal (the player's kind byte
// is signed, the team's unsigned, as in the original).
float kind_height_difference(uint32_t holder, uint32_t player) {
    constexpr float kStatusResult = 1.5f;
    constexpr uint8_t kStatusFixed = 0x4;
    constexpr uint32_t kOffsetY = 4;
    GuestFrame frame(4);  // the entity record word
    const uint32_t teamKind = load<uint8_t>(load<uint32_t>(player + kPlayerTeam) + kTeamKind);
    if ((load<uint8_t>(player + kPlayerStatus) & kStatusFixed) != 0) return kStatusResult;
    if (load<int8_t>(player + kPlayerKind) == static_cast<int32_t>(teamKind)) return 0.0f;
    const uint32_t entity = load<uint32_t>(holder + kPlayerEntity);
    store<uint32_t>(frame[0], entity);
    const float own = load<float>(kind_offset(entity, load<int8_t>(player + kPlayerKind)) + kOffsetY);
    const float team = load<float>(kind_offset(entity, static_cast<int32_t>(teamKind)) + kOffsetY);
    return team - own;
}

// ai_place_at_player_anchor: the placed record goes to anchor A (`which` == 1) or B of the player's current object, relative to
// the player's reference point and turned by its heading, plus the player's position. The x offset is mirrored when
// bit 1 of the player's flags is set.
void place_at_player_anchor(uint32_t player, uint32_t which, ContextPointer context) {
    GuestFrame frame(12);  // the sine, the cosine and the reference point's address
    const uint32_t placed = load<uint32_t>(context.address + kContextPlaced);
    const uint32_t object = object_record(context.address, load<int16_t>(player + kPlayerObject));
    store<uint32_t>(frame[8], player + kPlayerReferenceX);
    const float referenceZ = load<float>(player + kPlayerReferenceZ);
    const float referenceX = load<float>(player + kPlayerReferenceX);
    const uint32_t anchor = object + ((which & 0xFF) == 1 ? kObjectAnchorA : kObjectAnchorB);
    float ax = load<float>(anchor);
    const float az = load<float>(anchor + 4);
    if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) ax = -ax;
    const math::SineCosine unit = math::fsca_sin_cos(load<uint32_t>(player + kPlayerHeading));
    store<float>(frame[0], unit.sin);
    store<float>(frame[4], unit.cos);
    const float dx = ax - referenceX, dz = az - referenceZ;
    store<float>(placed + kPlacedX, unit.cos * dx + dz * unit.sin);
    store<float>(placed + kPlacedZ, dz * unit.cos - dx * unit.sin);
    store<float>(placed + kPlacedX, load<float>(placed + kPlacedX) + load<float>(player + kPlayerX));
    store<float>(placed + kPlacedZ, load<float>(placed + kPlacedZ) + load<float>(player + kPlayerZ));
}

// ai_place_at_turned_anchor: the record's (x, z) becomes the anchor (ax, az) turned by `heading` plus (dx, dz). The anchor is one
// of the object's two pairs, chosen by the fifth (stack) argument's low byte - a word some callers do not push, so
// the byte is whatever their frame holds there, exactly as in the original.
void place_at_turned_anchor(uint32_t /*unused*/, uint32_t objectIndex, uint32_t flags, uint32_t heading, float dx,
                            float dz, ContextPointer context) {
    const uint32_t selector = stack_argument<uint32_t>(0) & 0xFF;
    const uint32_t placed = load<uint32_t>(context.address + kContextPlaced);
    const uint32_t record = load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * objectIndex);
    const uint32_t anchor = record + (selector == 1 ? kObjectAnchorA : kObjectAnchorB);
    float ax = load<float>(anchor);
    const float az = load<float>(anchor + 4);
    if ((flags & kFlagMirror) != 0) ax = -ax;
    const math::SineCosine unit = math::fsca_sin_cos(heading & 0xFFFF);
    place_turned(placed, ax, az, unit, dx, dz);
}

// ai_place_at_kind_anchor: like ai_place_at_turned_anchor with the object's anchor A moved by the kind offset (x, z) of `player`'s kind
// before the mirroring and the turn.
void place_at_kind_anchor(uint32_t player, uint32_t objectIndex, uint32_t flags, uint32_t heading, float dx, float dz,
                          ContextPointer context) {
    constexpr uint32_t kOffsetZ = 8;
    GuestFrame frame(16);  // a saved register, the sine, the cosine and the kind offset's address
    const uint32_t placed = load<uint32_t>(context.address + kContextPlaced);
    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextObjects) + 4 * objectIndex);
    const uint32_t offset = kind_offset(object, load<int8_t>(player + kPlayerKind));
    store<uint32_t>(frame[8], offset);
    float ax = load<float>(object + kObjectAnchorA) + load<float>(offset);
    const float az = load<float>(object + kObjectAnchorA + 4) + load<float>(offset + kOffsetZ);
    if ((flags & kFlagMirror) != 0) ax = -ax;
    const math::SineCosine unit = math::fsca_sin_cos(heading & 0xFFFF);
    store<float>(frame[0], unit.sin);
    store<float>(frame[4], unit.cos);
    place_turned(placed, ax, az, unit, dx, dz);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C068AFC, ai_kind_height_difference, game::player::kind_height_difference)
VS2_GAME_FUNCTION(0x0C068B74, ai_place_at_player_anchor, game::player::place_at_player_anchor)
VS2_GAME_FUNCTION(0x0C068CB8, ai_place_at_turned_anchor, game::player::place_at_turned_anchor)
VS2_GAME_FUNCTION(0x0C068D30, ai_place_at_kind_anchor, game::player::place_at_kind_anchor)
