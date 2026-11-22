// A table of four 28-byte lane entries at 0C2E6534 with a pointer table at 0C2E65A4. Each entry holds its index
// (byte +0), a cleared byte and halfword (+1, +2) and three floats: a lateral position (+4, mirrored for even
// indices), 0 (+8) and a depth (+12).
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntries = 0x0C2E6534;
constexpr uint32_t kEntryPointers = 0x0C2E65A4;
constexpr uint32_t kEntrySize = 28;
constexpr uint32_t kEntryCount = 4;

constexpr uint32_t kEntryIndex = 0;     // byte
constexpr uint32_t kEntryFlag = 1;      // byte
constexpr uint32_t kEntryCounter = 2;   // halfword
constexpr uint32_t kEntryLateral = 4;   // float
constexpr uint32_t kEntryMiddle = 8;    // float
constexpr uint32_t kEntryDepth = 12;    // float

constexpr uint32_t kContextMatch = 28;  // in the context (r14): record whose byte at +204 is the match type
constexpr uint32_t kMatchType = 204;
constexpr uint32_t kContextClock = 52;  // in the context: record whose word at +48 is the elapsed time
constexpr uint32_t kClockElapsed = 48;

constexpr uint32_t kInitEntry = 0x0C08EA24;    // player_init_lane_entry(entry, index)
constexpr uint32_t kInitEntries = 0x0C08EA96;  // player_init_lane_entries()

}  // namespace

// player_init_lane_entry: entries 0 and 1 stand at lateral 53 and a depth of 5.76 (early in the match, or for match types 4
// and 8) or 4.16; entries 2 and 3 at lateral 12 and depth 34.25. Even entries take the negative lateral position.
void init_lane_entry(uint32_t entry, uint32_t index, ContextPointer context) {
    constexpr uint32_t kEarlyTime = 1800;
    constexpr float kNearLateral = 53.0f;
    constexpr float kWideDepth = 0x1.70a3d6p+2f;    // game value 5.75999975 (0x40B851EB)
    constexpr float kNarrowDepth = 0x1.0a3d70p+2f;  // game value 4.15999985 (0x40851EB8)
    constexpr float kFarLateral = 12.0f;
    constexpr float kFarDepth = 34.25f;
    store<uint8_t>(entry + kEntryIndex, static_cast<uint8_t>(index));
    store<uint8_t>(entry + kEntryFlag, 0);
    store<uint16_t>(entry + kEntryCounter, 0);
    if (load<uint8_t>(entry + kEntryIndex) >= 2) {
        store<float>(entry + kEntryLateral, kFarLateral);
        store<float>(entry + kEntryDepth, kFarDepth);
    } else {
        const uint8_t matchType = load<uint8_t>(load<uint32_t>(context.address + kContextMatch) + kMatchType);
        store<float>(entry + kEntryLateral, kNearLateral);
        const int32_t elapsed = load<int32_t>(load<uint32_t>(context.address + kContextClock) + kClockElapsed);
        const bool wide = !(elapsed >= static_cast<int32_t>(kEarlyTime)) || matchType == 4 || matchType == 8;
        store<float>(entry + kEntryDepth, wide ? kWideDepth : kNarrowDepth);
    }
    store<float>(entry + kEntryMiddle, 0.0f);
    if ((load<uint8_t>(entry + kEntryIndex) & 1) == 0) {
        store<float>(entry + kEntryLateral, -load<float>(entry + kEntryLateral));
    }
}

// player_init_lane_entries: fills the pointer table and initialises the four entries.
void init_lane_entries() {
    GuestFrame frame(28);  // five saved registers, the return address and MACL
    for (uint32_t index = 0; index < kEntryCount; ++index) {
        const uint32_t entry = kEntries + kEntrySize * index;
        store<uint32_t>(kEntryPointers + 4 * index, entry);
        call_game<void>(kInitEntry, entry, index);
    }
}

// player_init_lane_entries_alias: a second entry point that branches straight to init_lane_entries.
void init_lane_entries_alias() {
    tail_call_game<void>(kInitEntries);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C08EA24, player_init_lane_entry, game::player::init_lane_entry)
VS2_GAME_FUNCTION(0x0C08EA96, player_init_lane_entries, game::player::init_lane_entries)
VS2_GAME_FUNCTION(0x0C08EADC, player_init_lane_entries_alias, game::player::init_lane_entries_alias)
