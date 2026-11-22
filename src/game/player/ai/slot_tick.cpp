// The per-frame tick of the two AI "slots" at 0C2E6528 (two words, each pointing at a slot record whose byte at
// +13 is its phase: 0 idle, 1 moving). Depending on the match mode the slots are randomly re-placed and steered,
// or, during a countdown kept at 0C2E6530, steered every frame and occasionally restarted.
// The match context (r14) is a ContextPointer; its fields are named by offset.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlots = 0x0C2E6528;      // two words: slot records
constexpr uint32_t kSlotsBytes = 8;
constexpr int32_t kSlotCount = 2;
constexpr uint32_t kCountdown = 0x0C2E6530;  // u16 frame counter of the steering phase
constexpr uint32_t kMatchTimer = 0x0C29E19E;  // u16 frame counter (mode 1 runs the slots for its first 660 frames)

constexpr uint32_t kSlotPhase = 13;  // byte in a slot record
constexpr uint8_t kPhaseMoving = 1;

constexpr uint32_t kContextMatch = 52;  // word: match record (s16 +4 mode, s16 +16 phase, word +32 clock)
constexpr uint32_t kContextState = 32;  // word: record whose first byte is the game state
constexpr uint32_t kContextFlags = 36;  // word: record whose byte +2 enables the steering phase

constexpr uint32_t kRandomAbs = 0x0C10AA1C;      // rand_float_abs()
constexpr uint32_t kRandomPlace = 0x0C08F38E;    // rand_init_slot_pos(slot)
constexpr uint32_t kSteerSlot = 0x0C08F282;      // ai_slot_draw_billboard_frame(slot)
constexpr uint32_t kRestartSlot = 0x0C08F19C;    // sub_0c08f19c(slot)

uint32_t slot_at(int32_t index) { return load<uint32_t>(kSlots + 4 * index); }

// Idle slots are re-placed with probability 0.1 per frame; moving slots are steered.
void place_and_steer() {
    constexpr float kKeepChance = 0x1.cccccc0p-1f;  // game value 0.899999976 (0x3F666666)
    for (int32_t i = 0; i < kSlotCount; ++i) {
        if (load<int8_t>(slot_at(i) + kSlotPhase) == 0) {
            if (kKeepChance > call_game<float>(kRandomAbs)) call_game<void>(kRandomPlace, slot_at(i));
        }
        if (load<uint8_t>(slot_at(i) + kSlotPhase) == kPhaseMoving) call_game<void>(kSteerSlot, slot_at(i));
    }
}

}  // namespace

// ai_tick_slots @0C08F01A: AI slot tick. Match mode 1: place and steer for the first 660 frames. Phase 25 with
// the clock between 4000 and 5000 in game state 2: place and steer. Otherwise, when enabled, run a countdown of up
// to 90 frames that steers both slots every frame and, every 4th frame from frame 60 on (every frame before),
// restarts the first idle slot.
void tick_ai_slots(ContextPointer context) {
    constexpr int32_t kMode1 = 1;
    constexpr int32_t kMode1Frames = 660;
    constexpr int32_t kPlacementPhase = 25;
    constexpr int32_t kClockLow = 4000, kClockHigh = 5000;
    constexpr uint8_t kPlayingState = 2;
    constexpr int32_t kCountdownEnd = 90;
    constexpr int32_t kSparseFrom = 60;
    constexpr uint32_t kSparseMask = 3;

    GuestFrame frame(32);  // six saved registers, the return address and one local word
    if (load<int16_t>(load<uint32_t>(context.address + kContextMatch) + 4) == kMode1) {
        if (static_cast<int32_t>(load<uint16_t>(kMatchTimer)) >= kMode1Frames) return;
        place_and_steer();
        return;
    }
    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    if (load<int16_t>(match + 16) == kPlacementPhase && load<int32_t>(match + 32) > kClockLow &&
        !(load<int32_t>(match + 32) >= kClockHigh) &&
        load<uint8_t>(load<uint32_t>(context.address + kContextState)) == kPlayingState) {
        place_and_steer();
        return;
    }
    if (load<int8_t>(load<uint32_t>(context.address + kContextFlags) + 2) == 0) return;

    const int32_t count = load<uint16_t>(kCountdown);
    if (count == 0 || count >= kCountdownEnd) {
        store<int16_t>(kCountdown, 0);
        return;
    }
    store<int16_t>(kCountdown, static_cast<int16_t>(load<int16_t>(kCountdown) + 1));
    for (uint32_t entry = kSlots; entry < kSlots + kSlotsBytes; entry += 4) {
        call_game<void>(kSteerSlot, load<uint32_t>(entry));
    }
    const uint32_t elapsed = load<uint16_t>(kCountdown);
    if (static_cast<int32_t>(elapsed) >= kSparseFrom && (elapsed & kSparseMask) != 0) return;
    for (uint32_t entry = kSlots; entry < kSlots + kSlotsBytes; entry += 4) {
        if (load<int8_t>(load<uint32_t>(entry) + kSlotPhase) == 0) {
            call_game<void>(kRestartSlot, load<uint32_t>(entry));
            return;
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C08F01A, ai_tick_slots, game::player::tick_ai_slots)
