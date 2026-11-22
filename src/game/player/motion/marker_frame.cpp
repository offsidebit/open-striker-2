// A per-motion marker value: for some motions (identified by a kind byte and an id word) the game keeps a fixed
// value in code, a frame number by the look of its only caller (sub_0c06a9f8 compares it with the record's limit
// at +96 and truncates it to an integer). Motions without one get an extrapolation of the record's own floats
// instead: +116 plus 16 times +88 (the caller computes the same pair as +116 - 16 * +88, so they read like a
// current value and a per-step rate). Which event the marker stands for is not established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kMotionId = 0;         // word
constexpr uint32_t kMotionKind = 17;      // u8: 7, 8, 10 and 11 have markers
constexpr uint32_t kMotionRate = 88;      // float
constexpr uint32_t kMotionCurrent = 116;  // float

constexpr float kExtrapolationSteps = 16.0f;
constexpr float kNoMarker = 0.0f;

// The marker tables, one switch per kind as in the original's compare chains (kind 8 is a jump table over
// ids 44..58). Values are exact small integers.
float kind7_marker(uint32_t id) {
    switch (id) {
        case 59: return 11.0f;
        case 60: return 12.0f;
        case 61: return 24.0f;
        case 62: return 18.0f;
        case 63: return 34.0f;
        case 64: return 42.0f;
        case 65: return 38.0f;
        default: return kNoMarker;
    }
}

float kind8_marker(uint32_t id) {
    switch (id) {
        case 44: return 12.0f;
        case 45: return 11.0f;
        case 46: return 10.0f;
        case 47: return 16.0f;
        case 49: return 11.0f;
        case 50: return 11.0f;
        case 51: return 14.0f;
        case 52: return 15.0f;
        case 53: return 17.0f;
        case 54: return 15.0f;
        case 55: return 26.0f;
        case 56: return 26.0f;
        case 57: return 23.0f;
        case 58: return 24.0f;
        default: return kNoMarker;   // 48 too
    }
}

float kind10_marker(uint32_t id) {
    switch (id) {
        case 42: return 11.0f;
        case 351: return 13.0f;
        case 359: return 21.0f;
        case 362: return 10.0f;
        case 363: return 10.0f;
        default: return kNoMarker;
    }
}

float kind11_marker(uint32_t id) {
    switch (id) {
        case 101: return 21.0f;
        case 102: return 15.0f;
        case 103: return 12.0f;
        case 104: return 14.0f;
        case 105: return 11.0f;
        case 106: return 12.0f;
        case 107: return 11.0f;
        case 108: return 21.0f;
        case 109: return 18.0f;
        case 112: return 14.0f;
        case 113: return 14.0f;
        case 114: return 11.0f;
        case 115: return 12.0f;
        case 116: return 11.0f;
        case 117: return 11.0f;
        case 144: return 46.0f;
        case 145: return 37.0f;
        case 146: return 46.0f;
        case 147: return 35.0f;
        default: return kNoMarker;
    }
}

}  // namespace

// motion_marker_frame @0C06AE04: the kind byte selects the table, the id word (read once per table) the value; a value of
// zero (no marker) falls back to current + 16 * rate.
float motion_marker_frame(uint32_t motion) {
    float marker = kNoMarker;
    switch (load<uint8_t>(motion + kMotionKind)) {
        case 10: marker = kind10_marker(load<uint32_t>(motion + kMotionId)); break;
        case 7: marker = kind7_marker(load<uint32_t>(motion + kMotionId)); break;
        case 8: marker = kind8_marker(load<uint32_t>(motion + kMotionId)); break;
        case 11: marker = kind11_marker(load<uint32_t>(motion + kMotionId)); break;
        default: break;
    }
    if (marker != kNoMarker) return marker;
    const float current = load<float>(motion + kMotionCurrent);
    return kExtrapolationSteps * load<float>(motion + kMotionRate) + current;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06AE04, motion_marker_frame, game::player::motion_marker_frame)
