// Two once-per-frame dispatchers of a side's team routine (the first one runs as match mode 1's first routine).
// Each sets its own latch so that it runs once until the latch is cleared, then hands the side to one of three
// routines as a tail call: 0C0B8728 while the clock record's +84 is clear, no hold is pending (0C25B77C, or the match
// state's +176 is -2) and the clock mode allows it; else 0C0B87F4 when both sides' option blocks agree on their +14
// byte; else the dispatcher's own fall-back (0C0B8484 or 0C0B8A00). The routines' game meaning is not established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kModeAllowedBits = 0x0C113202;  // player_mode_allowed_bits(bit) -> non-zero when allowed
constexpr uint32_t kRoutineClock = 0x0C0B8728;     // sub_0c0b8728(side)
constexpr uint32_t kRoutineMatched = 0x0C0B87F4;   // sub_0c0b87f4(side)
constexpr uint32_t kFallbackA = 0x0C0B8484;        // sub_0c0b8484(side)
constexpr uint32_t kFallbackB = 0x0C0B8A00;        // sub_0c0b8a00(side)
constexpr uint32_t kLatchA = 0x0C2E6768, kLatchB = 0x0C2E676C;  // words: 1 once the dispatcher ran
constexpr uint32_t kHoldPending = 0x0C25B77C;      // word

// Saved r13 and pr, plus 8 bytes of locals.
constexpr uint32_t kFrameBytes = 4 + 4 + 8;

constexpr uint32_t kCtxState = 8;
constexpr uint32_t kCtxOptions = 12;
constexpr uint32_t kCtxClock = 52;
constexpr uint32_t kClockMode = 8;        // s16
constexpr uint32_t kClockBusy = 84;       // word
constexpr uint32_t kStateHolder = 176;    // word: -2 for none
constexpr int32_t kNoHolder = -2;
constexpr uint32_t kOptionsSideA = 36 + 14, kOptionsSideB = 36 + 36 + 14;  // s8: the two sides' +14 bytes
constexpr int16_t kModeAlwaysA = 1, kModeAlwaysB = 12;
constexpr int32_t kModeBit = 1;

int16_t clock_mode(ContextPointer context) {
    return load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMode);
}

// Picks the routine for this frame; 0 when the latch was already set.
uint32_t choose_routine(ContextPointer context, uint32_t latch, uint32_t fallback) {
    const GuestFrame frame(kFrameBytes);
    if (load<uint32_t>(latch) != 0) return 0;
    store<uint32_t>(latch, 1);
    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    if (load<uint32_t>(clock + kClockBusy) == 0) {
        const bool holdClear = load<uint32_t>(kHoldPending) == 0 ||
                               static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kCtxState) +
                                                                   kStateHolder)) == kNoHolder;
        if (holdClear) {
            const bool allowed =
                (load<int16_t>(clock + kClockMode) != 0 && call_game<int32_t>(kModeAllowedBits, kModeBit) != 0) ||
                clock_mode(context) == kModeAlwaysA || clock_mode(context) == kModeAlwaysB;
            if (allowed) return kRoutineClock;
        }
    }
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    if (load<int8_t>(options + kOptionsSideA) == load<int8_t>(options + kOptionsSideB)) return kRoutineMatched;
    return fallback;
}

void dispatch(ContextPointer context, uint32_t side, uint32_t latch, uint32_t fallback) {
    const uint32_t routine = choose_routine(context, latch, fallback);
    if (routine != 0) tail_call_game<void>(routine, side);
}

}  // namespace

// team_dispatch_side_routine_a @0C0B8B76 (side): the dispatcher with latch 0C2E6768 and fall-back 0C0B8484.
void dispatch_side_routine_a(uint32_t side, ContextPointer context) { dispatch(context, side, kLatchA, kFallbackA); }

// team_dispatch_side_routine_b @0C0B8C1A (side): the dispatcher with latch 0C2E676C and fall-back 0C0B8A00.
void dispatch_side_routine_b(uint32_t side, ContextPointer context) { dispatch(context, side, kLatchB, kFallbackB); }

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B8B76, team_dispatch_side_routine_a, game::player::dispatch_side_routine_a)
VS2_GAME_FUNCTION(0x0C0B8C1A, team_dispatch_side_routine_b, game::player::dispatch_side_routine_b)
