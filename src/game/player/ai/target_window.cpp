// AI test whether an action's distance threshold falls inside a player's current window (tentative name from the
// original analysis: ai_compute_target_priority). The action record's first word points at a type code; the
// threshold depends on that code (and, for codes 318..321, on the player profile's byte +24). The window is the
// player's float +1184 (start) and +1192 (length).
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerFlags = 24;         // word: bit 10 set and bit 11 clear accepts at once
constexpr uint32_t kPlayerProfile = 3328;
constexpr uint32_t kPlayerWindowStart = 1184;  // float
constexpr uint32_t kPlayerWindowLength = 1192;  // float
constexpr uint32_t kProfileSide = 24;         // s8: selects the second threshold of codes 318..321
constexpr uint32_t kAcceptBit = 10, kRejectBit = 11;

constexpr uint32_t kTypePriority = 0x0C0688BC;  // ai_type_priority(unused, record, mode) -> priority
constexpr int32_t kMinPriority = 2;

constexpr int32_t kTypeTwoWindows = 10;       // tests the windows at 17 and 31

// Threshold for a type code; 0 for codes without one.
float threshold_for(int32_t type, int8_t side) {
    switch (type) {
        case 4: return 17.0f;
        case 5: return 15.0f;
        case 8:
        case 9: return 9.0f;
        case 42: return 16.0f;
        case 43: return 23.0f;
        case 11: return 15.0f;
        case 318: return side == 0 ? 10.0f : 15.0f;
        case 319: return side == 0 ? 10.0f : 15.0f;
        case 320: return side == 0 ? 11.0f : 16.0f;
        case 321: return side == 0 ? 12.0f : 17.0f;
        case 322:
        case 323: return 18.0f;
        case 324:
        case 325: return 19.0f;
        case 455: return 25.0f;
        default: return 0.0f;
    }
}

// threshold > start and not threshold > start + length.
bool in_window(float threshold, float start, float length) {
    if (!(threshold > start)) return false;
    const float end = start + length;
    return !(threshold > end);
}

}  // namespace

// ai_target_in_window @0C0686F4: 1 when the action `record` applies to `player`, else 0.
int32_t target_in_window(uint32_t record, uint32_t player) {
    constexpr float kNearWindow = 17.0f, kFarWindow = 31.0f;
    GuestFrame frame(24);  // five saved registers and the return address
    const uint32_t flags = load<uint32_t>(player + kPlayerFlags);
    const uint32_t profile = load<uint32_t>(player + kPlayerProfile);
    if (((flags >> kAcceptBit) & 1) == 1 && ((flags >> kRejectBit) & 1) == 0) return 1;

    const int32_t side = load<int8_t>(profile + kProfileSide);
    const uint32_t typeRecord = load<uint32_t>(record);
    if (call_game<int32_t>(kTypePriority, record, typeRecord, side) < kMinPriority) return 0;

    const float start = load<float>(player + kPlayerWindowStart);
    const float length = load<float>(player + kPlayerWindowLength);
    const int32_t type = load<int32_t>(load<uint32_t>(record));
    if (type == kTypeTwoWindows) {
        if (kNearWindow > start && !(kNearWindow > start + length)) return 1;
        return in_window(kFarWindow, start, length) ? 1 : 0;
    }
    return in_window(threshold_for(type, load<int8_t>(profile + kProfileSide)), start, length) ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0686F4, ai_target_in_window, game::player::target_in_window)
