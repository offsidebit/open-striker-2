// Choosing which of the ball's predicted drop points a player goes for.
//
// The world keeps, from +15140, 16-byte drop records {x, y, z, sequence}: for each of three groups of seven
// height thresholds (0C1927AC, 28 bytes per group) the first predicted ball sample below that height, and when
// (match_ring_mark_drops). A point table (20-byte rows, chosen by ai_choose_target_point and ball_approach_choice)
// names the candidates: a threshold index, then two lists of record indexes - the first in the group of the
// player's state (+624), the second in the group of the player's byte +17.
#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kArgminFloat = 0x0C109F00;     // math_argmin_float(values, count) -> index of the smallest

constexpr uint32_t kThresholds = 0x0C1927AC;      // floats, 7 per group
constexpr uint32_t kThresholdGroup = 28;
constexpr uint32_t kCtxWorld = 0x04;
constexpr uint32_t kWorldDrops = 15140;           // drop records, 7 per group
constexpr uint32_t kDropGroup = 112, kDropSize = 16;
constexpr uint32_t kDropX = 0, kDropY = 4, kDropZ = 8, kDropSequence = 12;

// The point table row.
constexpr uint32_t kRowThreshold = 0;             // s8: threshold index within the group
constexpr uint32_t kRowFirstCount = 4, kRowFirstIndexes = 8;     // s32 count, s8 drop indexes
constexpr uint32_t kRowSecondCount = 12, kRowSecondIndexes = 16;

// The player record and its state record (+3328).
constexpr uint32_t kPlayerState = 3328;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerSecondGroup = 17;       // s8
constexpr uint32_t kStateGroup = 624;             // u8
constexpr uint32_t kStateFlags = 180;
constexpr uint32_t kFlagsNoHeightScale = 0x6C;    // any of these: the drop heights count once, else twice
constexpr uint32_t kStateHomeSequence = 966;      // u16
constexpr uint32_t kStateHomeX = 968, kStateHomeZ = 972;
constexpr uint32_t kStateReach = 984;
constexpr float kNearReach = 0x1.333330p+0f;      // 1.2 (0x3F999998)

constexpr float kNoDistance = 1000000.0f;         // an empty slot of the distance list
constexpr uint32_t kDistanceSlots = 4;
constexpr int32_t kNoDrop = 8;                    // the result when no drop point qualifies
// Six saved registers, four saved floats, pr, MACL and 64 bytes of locals; the distance list is at +48.
constexpr uint32_t kFrameBytes = 112, kLocalDistances = 48;

}  // namespace

// ai_choose_drop_point(player, row, now, outSequence, x, z; [stack] outX, outZ): among the row's drop records whose
// sequence is after `now`, picks the one nearest to the player - measured from the point above the player at twice
// the row's threshold height, with the drop height doubled too unless one of the state flags 0x6C is set. Every
// candidate of the first list takes a slot of the distance list (1e6 when it does not qualify); of the second list
// only the first qualifying one does, in the next slot. The chosen record's x, z and sequence are stored and its
// index returned. With no candidate the point is (x, z, now) when the state's reach (+984) is below 1.2, else the
// state's home point and sequence, and the result is 8.
//
// The original writes the distance list with one word per first-list entry and the second-list slot after them,
// in its four-slot local array; the game's point tables (0C163760..0C163838) list at most three first-list
// entries, so it stays inside the array.
int32_t choose_drop_point(uint32_t player, uint32_t row, uint32_t nowArg, uint32_t outSequence, float x, float z,
                          ContextPointer context) {
    const uint32_t outX = stack_argument(0), outZ = stack_argument(1);
    const SavedMacl savedMacl;    // the group products are muls.w / mulu.w; MACL is saved and restored
    GuestFrame frame(kFrameBytes);
    const uint32_t now = nowArg & 0xFFFF;

    const uint32_t state = load<uint32_t>(player + kPlayerState);
    const float playerX = load<float>(player + kPlayerX);
    const uint32_t threshold = kThresholds + kThresholdGroup * load<uint8_t>(state + kStateGroup) +
                               4 * signed_index(load<int8_t>(row + kRowThreshold));
    const float eyeHeight = load<float>(threshold) * 2.0f;
    const float playerZ = load<float>(player + kPlayerZ);
    const float heightScale = (load<uint32_t>(state + kStateFlags) & kFlagsNoHeightScale) == 0 ? 2.0f : 1.0f;

    const uint32_t distances = frame[kLocalDistances];
    for (uint32_t slot = kDistanceSlots; slot-- > 0;) store<float>(distances + 4 * slot, kNoDistance);

    auto squared_distance = [&](float dropX, float dropY, float dropZ) {
        const gfx::vector_unit::Vec4 d{playerX - dropX, eyeHeight - dropY * heightScale, playerZ - dropZ, 0.0f};
        return gfx::vector_unit::dot(d, d);
    };
    auto drop_record = [&](uint32_t group, uint32_t indexes, int32_t i) {
        return load<uint32_t>(context.address + kCtxWorld) + kWorldDrops + kDropGroup * group +
               kDropSize * signed_index(load<int8_t>(indexes + i));
    };

    // The first list: one slot per entry.
    int32_t slots = 0;
    for (int32_t i = 0; i < load<int32_t>(row + kRowFirstCount); ++i, ++slots) {
        const uint32_t drop = drop_record(load<uint8_t>(state + kStateGroup), row + kRowFirstIndexes, i);
        if (load<int32_t>(drop + kDropSequence) > static_cast<int32_t>(now)) {
            const float dz = load<float>(drop + kDropZ);
            const float dy = load<float>(drop + kDropY);
            store<float>(distances + 4 * slots, squared_distance(load<float>(drop + kDropX), dy, dz));
        }
    }

    // The second list: its first qualifying entry, in the slot after the first list's.
    bool secondFound = false;
    float secondX = x, secondZ = z;
    int32_t secondIndex = kNoDrop;
    uint32_t secondSequence = now;
    for (int32_t i = 0; i < load<int32_t>(row + kRowSecondCount); ++i) {
        const uint32_t group = static_cast<uint32_t>(load<int8_t>(player + kPlayerSecondGroup));
        const uint32_t drop = drop_record(group, row + kRowSecondIndexes, i);
        if (load<int32_t>(drop + kDropSequence) > static_cast<int32_t>(now)) {
            secondFound = true;
            const float dy = load<float>(drop + kDropY);
            secondX = load<float>(drop + kDropX);
            secondZ = load<float>(drop + kDropZ);
            secondSequence = load<uint32_t>(drop + kDropSequence);
            secondIndex = load<int8_t>(row + kRowSecondIndexes + i);
            store<float>(distances + 4 * slots, squared_distance(secondX, dy, secondZ));
            break;
        }
    }

    int32_t best = 0;
    if (load<int32_t>(row + kRowFirstCount) != 0) {
        const int32_t count = load<int32_t>(row + kRowFirstCount) + (secondFound ? 1 : 0);
        best = call_game<int32_t>(kArgminFloat, distances, count);
    }

    if (secondFound && best == slots) {
        store<float>(outX, secondX);
        store<float>(outZ, secondZ);
        store<uint32_t>(outSequence, secondSequence);
        return secondIndex;
    }
    if (load<float>(distances + 4 * best) == kNoDistance) {
        const uint32_t current = load<uint32_t>(player + kPlayerState);
        if (kNearReach > load<float>(current + kStateReach)) {
            store<float>(outX, x);
            store<float>(outZ, z);
            store<uint32_t>(outSequence, now);
        } else {
            store<float>(outX, load<float>(current + kStateHomeX));
            store<float>(outZ, load<float>(current + kStateHomeZ));
            store<uint32_t>(outSequence, load<uint16_t>(current + kStateHomeSequence));
        }
        return kNoDrop;
    }
    const uint32_t drop = drop_record(load<uint8_t>(state + kStateGroup), row + kRowFirstIndexes, best);
    store<float>(outX, load<float>(drop + kDropX));
    store<float>(outZ, load<float>(drop + kDropZ));
    store<uint32_t>(outSequence, load<uint32_t>(drop + kDropSequence));
    return load<int8_t>(row + kRowFirstIndexes + best);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E2330, ai_choose_drop_point, game::player::choose_drop_point)
