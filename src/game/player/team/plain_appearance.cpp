// The plain appearance of a player record (see player_parts.cpp for the fields): the first body record's scale and
// triples, the default slot rows in the four parts, and - on 20 February, in the first 1200 ticks of the clock - a
// different id in slot 1 of every part and a size of 2 at +1260..+1268 and +1516.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClockDate = 0x0C10A13A;  // engine_get_clock_year_month_day(&year, &month, &day)

constexpr uint32_t kBodyRecords = 0x0C163668;  // word: the first body record
constexpr uint32_t kBodyScale = 280;           // float in a body record
constexpr uint32_t kDefaultSlots = 0x0C15EAA0;   // 16 halfwords: part 1's default slots
constexpr uint32_t kDefaultSlotsB = 0x0C15EAC0;  // 16 halfwords: the other parts' default slots

// The player record.
constexpr uint32_t kPlayerFlags = 83;      // byte: bit 2 set here
constexpr uint32_t kPlayerParts = 3332;    // four 38-byte parts of 19 halfword slots
constexpr uint32_t kPartSize = 38;
constexpr uint32_t kDefaultSlotBytes = 32;  // slots 0..15 come from the tables; 16..18 are cleared to 0xFFFF
constexpr uint32_t kPlayerScale = 3488;     // float
constexpr uint32_t kPlayerTriples = 3492;   // 23 float triples
constexpr uint32_t kTriplesBytes = 276;
constexpr uint32_t kPlayerSizes = 1260;     // three floats
constexpr uint32_t kPlayerSizeExtra = 1516; // float

constexpr uint32_t kCtxClock = 52;   // pointer: the clock record
constexpr uint32_t kClockTicks = 48;  // word

constexpr uint8_t kFlagPlain = 4;
constexpr uint16_t kSlotUnused = 0xFFFF;
constexpr uint32_t kSlotId = 2;  // slot 1 of a part
constexpr uint16_t kFestiveIdA = 16386, kFestiveIdB = 16387;
constexpr int32_t kFestiveTicks = 1200;

uint32_t part(uint32_t player, uint32_t index) { return player + kPlayerParts + index * kPartSize; }

}  // namespace

// player_store_pose_pair_3488 @0C0E03A0.
void set_plain_appearance(uint32_t player, ContextPointer context) {
    const GuestFrame frame(20);  // r13, the return address and three local words (year +8, month +0, day +4)
    uint32_t body = load<uint32_t>(kBodyRecords);
    store<uint32_t>(player + kPlayerScale, load<uint32_t>(body + kBodyScale));
    store<uint8_t>(player + kPlayerFlags, static_cast<uint8_t>(load<int8_t>(player + kPlayerFlags) | kFlagPlain));
    for (uint32_t offset = 0;;) {
        for (uint32_t k = 0; k < 12; k += 4, body += 4) {
            store<uint32_t>(player + kPlayerTriples + offset + k, load<uint32_t>(body));
        }
        offset += 12;
        if (offset >= kTriplesBytes) break;
        loop_back_edge(0x0C0E03C2);
    }
    for (uint32_t offset = 0;;) {
        store<uint16_t>(part(player, 0) + offset, load<uint16_t>(kDefaultSlotsB + offset));
        store<uint16_t>(part(player, 1) + offset, load<uint16_t>(kDefaultSlots + offset));
        store<uint16_t>(part(player, 2) + offset, load<uint16_t>(kDefaultSlotsB + offset));
        store<uint16_t>(part(player, 3) + offset, load<uint16_t>(kDefaultSlotsB + offset));
        offset += 2;
        if (offset >= kDefaultSlotBytes) break;
        loop_back_edge(0x0C0E03F0);
    }
    for (uint32_t slot = kDefaultSlotBytes; slot < kPartSize; slot += 2) {
        for (uint32_t index = 4; index-- > 0;) store<uint16_t>(part(player, index) + slot, kSlotUnused);
    }

    call_game<void>(kClockDate, frame[8], frame[0], frame[4]);
    if (load<uint32_t>(frame[0]) != 2 || load<uint32_t>(frame[4]) != 20) return;
    if (load<int32_t>(load<uint32_t>(context.address + kCtxClock) + kClockTicks) >= kFestiveTicks) return;
    store<uint16_t>(part(player, 1) + kSlotId, kFestiveIdA);
    store<uint16_t>(part(player, 0) + kSlotId, kFestiveIdA);
    const float size = 1.0f + 1.0f;
    store<uint16_t>(part(player, 3) + kSlotId, kFestiveIdB);
    store<uint16_t>(part(player, 2) + kSlotId, kFestiveIdB);
    store<float>(player + kPlayerSizes + 8, size);
    store<float>(player + kPlayerSizes + 4, size);
    store<float>(player + kPlayerSizes, size);
    store<float>(player + kPlayerSizeExtra, size);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E03A0, player_store_pose_pair_3488, game::player::set_plain_appearance)
