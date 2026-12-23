// Small resets and tests on the 44-byte-strided AI records and the per-slot tables. Offsets are written out; the
// meaning of most fields is not established.
#include <cmath>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "last_float.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

float game_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

constexpr uint32_t kContextMaskA = 68;      // word: bit mask
constexpr uint32_t kContextMaskB = 72;      // word: bit mask
constexpr uint32_t kContextRecordArray = 76;
constexpr uint32_t kSubRecordStride = 44;

}  // namespace

// Sets bytes +38 and +39 of the three 44-byte sub-records at +0, +44 and +88 to -2, then clears the words at +160 and
// +164, the byte at +288 and the word at +320.
void reset_sub_records(uint32_t record) {
    constexpr int8_t kNone = -2;
    uint32_t sub = record + 2 * kSubRecordStride;
    do {
        store<int8_t>(sub + 39, kNone);
        store<int8_t>(sub + 38, kNone);
        sub -= kSubRecordStride;
    } while (sub >= record);
    store<uint32_t>(record + 160, 0);
    store<uint32_t>(record + 164, 0);
    store<uint8_t>(record + 288, 0);
    store<uint32_t>(record + 320, 0);
}

// 1 when row `*index_address` of the 44-byte table at 0x0C192EC8 shares any bit with either of the context's two
// masks (+68, +72) in its words +32, +28, +40 or +36; 0 when none do.
int32_t table_row_overlaps_masks(uint32_t index_address, ContextPointer context) {
    constexpr uint32_t kTable = 0x0C192EC8;
    const uint32_t row = kTable + load<uint32_t>(index_address) * kSubRecordStride;
    const uint32_t mask_a = load<uint32_t>(context.address + kContextMaskA);
    const uint32_t first = load<uint32_t>(row + 32);
    if (first & mask_a) return 1;
    if (first & load<uint32_t>(context.address + kContextMaskB)) return 1;
    for (const uint32_t offset : {28u, 40u, 36u}) {
        if (load<uint32_t>(row + offset) & mask_a) return 1;
        if (load<uint32_t>(row + offset) & load<uint32_t>(context.address + kContextMaskB)) return 1;
    }
    return 0;
}

// 1 when |scale_check| exceeds 3.66 and the slot record the index selects holds the code 2 in the byte its float +72
// (times 33.37) selects against `value` (+60 when value is above it, +61 otherwise); 0 otherwise.
int32_t slot_code_is_two(uint32_t index, float value, float scale_check, ContextPointer context) {
    set_last_float(value);
    const float limit = game_float(0x406A3D70);
    if (!(std::fabs(scale_check) > limit)) return 0;
    const uint32_t record = load<uint32_t>(context.address + kContextRecordArray + index * 4);
    const float scaled = load<float>(record + 72) * game_float(0x42057AE1);
    const int32_t code = value > scaled ? load<int8_t>(record + 60) : load<int8_t>(record + 61);
    return code == 2 ? 1 : 0;
}

// Marks `record` as handling `source`: word +168 = 1, the byte in the current sub-record (index from +132) at +38 is
// the source's id byte (+12), clears byte +172 and word +160, sets word +284, copies the word +52 of the source's
// profile into +220 and clears byte +288.
void begin_record_for_source(uint32_t record, uint32_t source) {
    constexpr uint32_t kProfile = 3328;
    store<uint32_t>(record + 168, 1);
    const uint32_t sub = load<uint8_t>(record + 132);
    store<int8_t>(record + sub * kSubRecordStride + 38, load<int8_t>(source + 12));
    store<uint8_t>(record + 172, 0);
    store<uint32_t>(record + 160, 0);
    store<uint32_t>(record + 284, 1);
    store<uint32_t>(record + 220, load<uint32_t>(load<uint32_t>(source + kProfile) + 52));
    store<uint8_t>(record + 288, 0);
}

// Level 0..5 of the float at +164 against 0.55, 1.1, 1.5, 1.9 and 2.25, stored in the byte at +17.
void store_speed_level(uint32_t record) {
    constexpr uint32_t kSpeedFloat = 164;
    constexpr uint32_t kLevelByte = 17;
    const uint32_t thresholds[5] = {0x40100000, 0x3FF33333, 0x3FC00000, 0x3F8CCCCC, 0x3F0CCCCC};
    uint8_t level = 0;
    for (uint32_t i = 0; i < 5; ++i) {
        if (load<float>(record + kSpeedFloat) > game_float(thresholds[i])) {
            level = static_cast<uint8_t>(5 - i);
            break;
        }
    }
    store<uint8_t>(record + kLevelByte, level);
}

// Distance in the x/z plane from the ball to the point stored at +0/+4 of the 44-byte sub-record the record's byte
// +132 selects; 0 below a tiny threshold.
float ball_distance_to_point(uint32_t record, ContextPointer context) {
    constexpr uint32_t kWorld = 4;
    constexpr uint32_t kWorldBall = 14488;
    const uint32_t world = load<uint32_t>(context.address + kWorld);
    const uint32_t point = record + load<uint8_t>(record + 132) * kSubRecordStride;
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float dx = load<float>(ball + 8) - load<float>(point);
    const float dz = load<float>(ball + 16) - load<float>(point + 4);
    float sum = dz * dz;
    sum = dx * dx + sum;
    if (game_float(0x33D6BF94) > sum) return 0.0f;
    return std::sqrt(sum);
}

// Picks the player's state word at +1228 (25 or 29) from a threshold comparison on the player's floats at +1184 and
// +1192 against half of (or a multiple of) the float at +116 of the player's entry; always sets the byte at +46 of
// `record` to 1. `mode` 0 / 1 and `kind` 2 select the variants; any other `mode` only sets the byte.
void select_state_word(uint32_t record, uint32_t player, uint32_t kind_in, uint32_t mode_in, ContextPointer context) {
    constexpr uint32_t kEntryTable = 56;
    constexpr uint32_t kWorld = 4;
    constexpr uint32_t kBallOutFlag = 14680;
    constexpr uint32_t kPlayerState = 1228;
    constexpr uint32_t kPlayerValue = 1184;
    constexpr uint32_t kPlayerRate = 1192;
    constexpr uint32_t kEntryLimit = 116;
    constexpr uint32_t kStateA = 25;
    constexpr uint32_t kStateB = 29;
    const uint32_t kind = kind_in & 0xFF;
    const uint32_t mode = mode_in & 0xFF;
    const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + kEntryTable) +
                                          static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(player + 68))) * 4);
    const auto ball_out = [&]() { return load<int8_t>(load<uint32_t>(context.address + kWorld) + kBallOutFlag) == 1; };
    uint32_t state = 0;
    bool set = true;
    if (mode == 0) {
        state = (ball_out() || kind == 2) ? kStateA : kStateB;
    } else if (mode == 1) {
        if (kind == 2) {
            const float half_limit = load<float>(entry + kEntryLimit) / (1.0f + 1.0f);
            if (load<float>(player + kPlayerValue) > half_limit) {
                float bound = load<float>(entry + kEntryLimit);
                bound = game_float(0x40C00000) * load<float>(player + kPlayerRate) + bound;
                state = load<float>(player + kPlayerValue) > bound ? kStateA : kStateB;
            } else {
                state = ball_out() ? kStateA : kStateB;
            }
        } else {
            const float twelve = game_float(0x41400000);
            const float limit = load<float>(entry + kEntryLimit);
            bool compare = false;
            if (!(twelve > limit)) {
                const float half_limit = limit / (1.0f + 1.0f);
                compare = load<float>(player + kPlayerValue) > half_limit;
            }
            if (compare) {
                float bound = load<float>(entry + kEntryLimit);
                bound = twelve * load<float>(player + kPlayerRate) + bound;
                state = load<float>(player + kPlayerValue) > bound ? kStateA : kStateB;
            } else {
                state = ball_out() ? kStateA : kStateB;
            }
        }
    } else {
        set = false;
    }
    if (set) store<uint32_t>(player + kPlayerState, state);
    store<uint8_t>(record + 46, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AD7DE, ai_record_reset_entries, game::player::reset_sub_records)
VS2_GAME_FUNCTION(0x0C09C7B8, ai_table_row_overlaps_masks, game::player::table_row_overlaps_masks)
VS2_GAME_FUNCTION(0x0C0B10BE, ai_slot_code_is_two, game::player::slot_code_is_two)
VS2_GAME_FUNCTION(0x0C0A2008, ai_store_speed_level, game::player::store_speed_level)
VS2_GAME_FUNCTION(0x0C0B13A8, ball_dist_to_point, game::player::ball_distance_to_point)
VS2_GAME_FUNCTION(0x0C05DB74, ai_select_state_word, game::player::select_state_word)
VS2_GAME_FUNCTION(0x0C0B06EC, ai_begin_record_for_source, game::player::begin_record_for_source)
