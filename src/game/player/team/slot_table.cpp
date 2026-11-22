// The action slot table of the player records.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Rows of 20 bytes, one per action slot (19 of them): byte +0 is the slot kind, word +16 a duration.
constexpr uint32_t kSlotTable = 0x0C1638A0;
constexpr uint32_t kSlotRowSize = 20;
constexpr int32_t kSlotCount = 19;

// True when the record's state bytes +765 / +766 name one of the states that keep the longer timer.
bool holds_long_timer(uint32_t record) {
    constexpr uint32_t kStateA = 765, kStateB = 766;
    const uint32_t a = load<uint8_t>(record + kStateA);
    if (a >= 9 && a <= 14) return true;
    const uint32_t b = load<uint8_t>(record + kStateB);
    return b == 2 || b == 3 || b == 6 || b == 10 || b == 7;
}

}  // namespace

// Loads action slot `slot` into the record: its duration (+40), phase (+28/+32) and timer (+36) are set from the slot's
// kind (0..): kinds 1 and 4 give phase 4, kind 2 (and kind 3 when allowed) phase 2, kind 3 on its own phase 3 with a
// match-dependent timer (20 or 1); other kinds clear the record's phase to -1.
void player_refresh_slot_table(uint32_t record, int32_t slot, ContextPointer context) {
    constexpr uint32_t kFlag = 104, kOwner = 4, kTimer = 36, kDuration = 40, kPhase = 32, kPhaseCopy = 28,
                       kCounter = 48;
    constexpr uint32_t kRowKind = 0, kRowDuration = 16;
    constexpr uint32_t kCtxPointer = 16, kPointerOwner = 16, kWorldMode = 14680, kClockMode = 16;
    constexpr uint32_t kLongTimer = 50, kShortTimer = 30, kMatchTimer = 20;
    const MatchContext ctx(context);
    if (static_cast<int8_t>(slot) >= kSlotCount) return;
    const uint32_t row =
        kSlotTable + kSlotRowSize * static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(slot)));
    const uint8_t kind = load<uint8_t>(row + kRowKind);
    const uint32_t holder = context_word(context, kCtxPointer);
    const uint32_t holderWord = load<uint32_t>(holder);
    const uint32_t zero = 0;
    auto set_phase = [&](uint32_t phase) {
        store<uint32_t>(record + kDuration, load<uint32_t>(row + kRowDuration));
        store<uint32_t>(record + kCounter, zero);
        store<uint32_t>(record + kPhase, phase);
        store<uint32_t>(record + kPhaseCopy, phase);
    };
    if (load<int8_t>(record + kFlag) == 0) {
        bool direct;
        if (kind == 3) {
            direct = holderWord == 0;
        } else {
            direct = false;
        }
        if (!direct) {
            direct = load<uint32_t>(holder + kPointerOwner) == load<uint32_t>(record + kOwner) && holderWord == 1;
        }
        if (direct) {
            set_phase(3);
            store<uint32_t>(record + kTimer, load<int8_t>(ctx.world() + kWorldMode) == 1 ? kMatchTimer : 1);
            return;
        }
    }
    if (kind == 1 || kind == 4) {
        set_phase(4);
    } else if (kind == 2 || (kind == 3 && load<int8_t>(record + kFlag) == 1 &&
                             load<int16_t>(context_word(context, kCtxClock) + kClockMode) != 7)) {
        set_phase(2);
    } else {
        const uint32_t none = 0xFFFFFFFF;
        store<uint32_t>(record + kCounter, zero);
        store<uint32_t>(record + kTimer, zero);
        store<uint32_t>(record + kDuration, zero);
        store<uint32_t>(record + kPhase, none);
        store<uint32_t>(record + kPhaseCopy, none);
        return;
    }
    store<uint32_t>(record + kTimer, holds_long_timer(record) ? kLongTimer : kShortTimer);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E7654, player_refresh_slot_table, game::player::player_refresh_slot_table)
