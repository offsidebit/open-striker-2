// Byte-table lookups and the distance-to-speed curve of the player code.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {

// A signed byte of one of eight 11-wide tables, as a float. `kind` selects the table (0..3), `row` the row: rows below
// 24 live in the first group of tables, the others (row - 24) in the second; `column` is the offset inside the row.
// Unknown kinds give 0. The tables are plain byte arrays in the game data.
float table_byte_as_float(uint32_t kind, uint32_t row, uint32_t column) {
    constexpr int32_t kRowsInFirstGroup = 24;
    constexpr int32_t kRowWidth = 11;
    // Base addresses per kind 0, 1, 2, 3 for the first and the second group of rows.
    constexpr uint32_t kFirstGroup[4] = {0x0C13B450, 0x0C13B768, 0x0C13B558, 0x0C13B660};
    constexpr uint32_t kSecondGroup[4] = {0x0C13B870, 0x0C13BA6A, 0x0C13B96D, 0x0C13BB67};
    const int32_t kindValue = static_cast<int8_t>(kind);
    const int32_t rowValue = static_cast<int8_t>(row);
    const int32_t columnValue = static_cast<int8_t>(column);
    if (kindValue < 0 || kindValue > 3) return 0.0f;
    if (rowValue < kRowsInFirstGroup) {
        const uint32_t address = kFirstGroup[kindValue] + static_cast<uint32_t>(kRowWidth * rowValue) +
                                 static_cast<uint32_t>(columnValue);
        return static_cast<float>(load<int8_t>(address));
    }
    const int32_t shifted = static_cast<int8_t>(row - kRowsInFirstGroup);
    const uint32_t address = kSecondGroup[kindValue] + static_cast<uint32_t>(kRowWidth * shifted) +
                             static_cast<uint32_t>(columnValue);
    return static_cast<float>(load<int8_t>(address));
}

// Sets the speed word (+72, a float) of record `record` from the distance between a player and a point: the point is
// the record's own distance (+64) when its word at +16 is not -2, else the offset of `player` (floats +1136/+1144) from
// the
// position of its team (float +72 of the team record scaled by 52.614...). The speed is 50 up to a distance of 10, then
// a ramp (4 per unit, centred on 15) to 15, a ramp of 2 per unit (centred on 20) to 20, one centred on 25 to 25, and 90
// beyond.
void set_speed_by_distance(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kRecordPending = 16, kRecordDistance = 64, kRecordSpeed = 72;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerSide = 14;
    constexpr uint32_t kTeamScale = 72;
    const float kUnitScale = float_from_bits(0x425274D1);
    const float kNegativeZero = float_from_bits(0x80000000);
    const float kEpsilon = float_from_bits(0x33D6BF94);
    const MatchContext ctx(context);

    float distance;
    if (static_cast<int32_t>(load<uint32_t>(record + kRecordPending)) == -2) {
        const float x = load<float>(player + kPlayerX);
        const float z = load<float>(player + kPlayerZ);
        const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
        const float scaled = load<float>(team + kTeamScale) * kUnitScale;
        const float dz = z + kNegativeZero;
        const float dx = x - scaled;
        const float dz2 = dz * dz;
        const float sumSquares = dx * dx + dz2;
        distance = kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
    } else {
        distance = load<float>(record + kRecordDistance);
    }

    float speed;
    if (10.0f > distance) {
        speed = 50.0f;
    } else if (15.0f > distance) {
        speed = 4.0f * (distance + -15.0f) + 50.0f;
    } else if (20.0f > distance) {
        speed = 2.0f * (distance + -20.0f) + 70.0f;
    } else if (25.0f > distance) {
        speed = 2.0f * (distance + -25.0f) + 80.0f;
    } else {
        speed = 90.0f;
    }
    store<float>(record + kRecordSpeed, speed);
}

// Copies the animation words of the pose selected by a player's state bytes into the player's two animation slots
// (6-byte slots from +3340, +3376, +3414 and +3452; two slots each). The state byte +16 picks the pose set (1, 7: 4;
// 2, 22: 6; 0: 8; 9: 10; 15: 12; otherwise 2 when byte +17 is 2, else 0) and indexes each table row; entries equal to
// 0xFFFF leave the slot alone. Nothing happens for a player whose byte +13 is set, or whose bytes +16 and +14 match
// the pair kept at +34/+35 of the record the context has at +12.
void copy_pose_animation(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerFlag = 13, kPlayerSide = 14, kPlayerPose = 16, kPlayerKind = 17;
    constexpr uint32_t kCtxPair = 12, kPairPose = 34, kPairSide = 35;
    constexpr uint32_t kSlotBase = 3332;
    constexpr uint32_t kSlotA = 8, kSlotB = 44, kSlotC = 82, kSlotD = 120;  // offsets from +3332 of the four slot kinds
    constexpr uint32_t kSlotStride = 6;
    constexpr uint32_t kPoseTable = 0x0C1944AC;  // 16-byte rows of four pointers to arrays of u16 words
    constexpr uint32_t kRowSize = 16;
    constexpr uint32_t kUnset = 0xFFFF;
    constexpr uint32_t kRows = 2;

    if (load<int8_t>(player + kPlayerFlag) != 0) return;
    const int32_t pose = load<int8_t>(player + kPlayerPose);
    const uint32_t pair = load<uint32_t>(context.address + kCtxPair);
    const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide)));
    if (load<uint8_t>(pair + kPairSide) == side &&
        static_cast<uint32_t>(pose) == load<uint8_t>(pair + kPairPose)) {
        return;
    }
    uint32_t set = load<int8_t>(player + kPlayerKind) == 2 ? 2 : 0;
    switch (pose) {
        case 7: case 1: set = 4; break;
        case 2: case 22: set = 6; break;
        case 0: set = 8; break;
        case 9: set = 10; break;
        case 15: set = 12; break;
        default: break;
    }
    const uint32_t first = set & 0xFF;
    const uint32_t byteOffset = static_cast<uint32_t>(pose) << 1;
    for (uint32_t row = 0; row < kRows; ++row) {
        const uint32_t base = kPoseTable + kRowSize * (first + row);
        const uint32_t slot = player + kSlotBase + kSlotStride * row;
        const uint32_t destinations[4] = {slot + kSlotA, slot + kSlotB, slot + kSlotC, slot + kSlotD};
        for (uint32_t table = 0; table < 4; ++table) {
            const uint32_t value = load<uint16_t>(load<uint32_t>(base + 4 * table) + byteOffset);
            if (value != kUnset) store<uint16_t>(destinations[table], static_cast<uint16_t>(value));
        }
    }
}

// Starts the animation clip a player's state byte (+16) names: refreshes the clip bytes (+17, +18) from the clip row,
// then copies the clip's animation words into the player's slots at +3340 and +3346 (always) and +3376, +3414, +3452,
// +3382, +3420 and +3458 (only for a player whose byte +13 is zero), skipping slots that hold 0xFFFF. Does nothing for
// a player whose flag byte +83 has bit 4 set, or whose bytes +16 and +14 match the pair at +34/+35 of the context's
// record at +12.
void start_state_clip(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerFlags = 83, kPlayerSide = 14, kPlayerPose = 16, kPlayerClipBits = 17,
                       kPlayerClipByte = 18, kPlayerStyle = 13;
    constexpr uint32_t kCtxPair = 12, kPairPose = 34, kPairSide = 35, kCtxModeRecord = 52, kCtxTeams = 76;
    constexpr uint32_t kClipTables = 0x0C1651BC;  // word per pose: base of its 14-byte clip rows
    constexpr uint32_t kClipRowSize = 14;
    constexpr uint32_t kAnimTables = 0x0C193A50;  // word per pose: base of its 128-byte animation rows
    constexpr uint32_t kAnimRowShift = 7;
    constexpr uint32_t kTeamKind = 2;
    constexpr int32_t kTeamKindSpecial = 37;
    constexpr uint32_t kSpecialClip = 0x0C0FEFCA;  // sub_0c0fefca(team record, style, 0) -> clip index
    constexpr uint32_t kModeRecordFlag = 4;        // s16 in the mode record: 1 clears the clip bits
    constexpr uint32_t kClipBitsOffset = 0, kClipByteOffset = 10, kClipAnimRow = 12;
    constexpr uint32_t kSavedBytes = 20;           // two saved registers, return address, MACL and one local
    constexpr int16_t kUnset = -1;
    struct Copy {
        uint32_t slot;
        uint32_t source;
    };
    constexpr Copy kAlways[] = {{3340, 8}, {3346, 14}};
    constexpr Copy kStyled[] = {{3376, 38}, {3414, 70}, {3452, 102}, {3382, 44}, {3420, 76}, {3458, 108}};

    const SavedMacl savedMacl;
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(side));
    if ((load<int8_t>(player + kPlayerFlags) & 4) != 0) return;
    const uint32_t pair = load<uint32_t>(context.address + kCtxPair);
    const int32_t pose = load<int8_t>(player + kPlayerPose);
    if (static_cast<int32_t>(load<uint8_t>(pair + kPairSide)) == side &&
        static_cast<int32_t>(load<uint8_t>(pair + kPairPose)) == pose) {
        return;
    }
    const GuestFrame frame(kSavedBytes);
    const uint32_t clipBase = load<uint32_t>(kClipTables + 4 * static_cast<uint32_t>(pose));
    store<uint32_t>(frame[0], clipBase);
    const int32_t style = load<int8_t>(player + kPlayerStyle);
    int32_t clip = style;
    if (load<int8_t>(team + kTeamKind) == kTeamKindSpecial) {
        clip = static_cast<int32_t>(call_game<uint32_t>(kSpecialClip, team, static_cast<uint32_t>(style), 0u));
    }
    const uint32_t row = load<uint32_t>(frame[0]) + kClipRowSize * static_cast<uint32_t>(clip);
    if (load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeRecordFlag) == 1) {
        store<uint8_t>(player + kPlayerClipBits, 0);
    } else {
        store<uint8_t>(player + kPlayerClipBits, static_cast<uint8_t>(load<int8_t>(row + kClipBitsOffset) & 3));
    }
    store<uint8_t>(player + kPlayerClipByte, load<uint8_t>(row + kClipByteOffset));
    const uint32_t animBase = load<uint32_t>(kAnimTables + 4 * static_cast<uint32_t>(pose)) +
                              (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kClipAnimRow)))
                               << kAnimRowShift);
    for (const Copy& copy : kAlways) {
        if (load<int16_t>(player + copy.slot) != kUnset) {
            store<uint16_t>(player + copy.slot, load<uint16_t>(animBase + copy.source));
        }
    }
    if (load<int8_t>(player + kPlayerStyle) != 0) return;
    for (const Copy& copy : kStyled) {
        if (load<int16_t>(player + copy.slot) != kUnset) {
            store<uint16_t>(player + copy.slot, load<uint16_t>(animBase + copy.source));
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C96EA, player_table_byte_as_float, game::player::table_byte_as_float)
VS2_GAME_FUNCTION(0x0C0F742C, player_set_speed_by_distance, game::player::set_speed_by_distance)
VS2_GAME_FUNCTION(0x0C0E0106, player_copy_pose_animation, game::player::copy_pose_animation)
VS2_GAME_FUNCTION(0x0C0E0234, player_start_state_clip, game::player::start_state_clip)
