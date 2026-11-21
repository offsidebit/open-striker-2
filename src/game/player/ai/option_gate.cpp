// The last gate of an action option found by the option search (ai_option_search and its neighbours): before the
// option is taken and its timing sampled, it must pass a list of vetoes about the ball, the match event queue A,
// the option's own entry id and flags, the action slot's code and - for option codes 4 and 5 - the state of the
// player and of the other team's focus player. Returns 1 when the option may be taken.
//
// Which game situation each veto stands for is mostly not known; the tests and their order are those of the
// original and the offsets are written out.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kQueuePeek = 0x0C0719CE;   // match_queue_a_peek(world, offset): entry, -1 for none
constexpr uint32_t kAngleGate = 0x0C05D10C;   // ai_angle_gate(slot, player, option, side): 0 vetoes

// Context words.
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextOptionTable = 56;  // table of option records by option id; word +100 is a kind
constexpr uint32_t kContextTeams = 76;        // team record per team slot
constexpr uint32_t kContextPlayers = 196;     // player record per player number

// World record.
constexpr uint32_t kWorldRingCounter = 4;
constexpr uint32_t kWorldQueueEnd = 8;        // compared with the option's time
constexpr uint32_t kWorldQueueEntries = 152;  // 28-byte entries, float +24
constexpr uint32_t kWorldQueueCursor = 14632, kWorldQueueMark = 14636;
constexpr uint32_t kWorldFlag14680 = 14680;   // signed byte
constexpr uint32_t kWorldOwner = 14504;       // word: number of the player owning the ball
constexpr uint32_t kWorldOptionRecord = 15496;    // word: record whose byte +17 is a selector
constexpr uint32_t kWorldFlag15504 = 15504;   // signed byte
constexpr uint32_t kWorldQueueHeld = 15505;   // byte: non-zero skips the owner's queue test
constexpr uint32_t kQueueEntrySize = 28, kQueueEntryMask = 511, kQueueEntryValue = 24;

// Action slot record.
constexpr uint32_t kSlotEntry = 0;            // word: action entry (id word +0, byte +18, 12-byte rows from +48)
constexpr uint32_t kSlotCode = 199;           // byte: the slot's action code
constexpr uint32_t kEntryFlag18 = 18;
constexpr uint32_t kEntryRows = 48, kRowSize = 12, kRowValue = 4;   // float per row, by the player's byte +17

// Option record.
constexpr uint32_t kOptionId = 0;
constexpr uint32_t kOptionSelector = 17;      // byte
constexpr uint32_t kOptionFlags = 25;         // signed byte: bit 0
constexpr uint32_t kOptionKind = 100;         // word of the option-table record

// Player and team records.
constexpr uint32_t kPlayerNumber = 12;        // signed byte
constexpr uint32_t kPlayerTeamSlot = 14;      // signed byte
constexpr uint32_t kPlayerOtherTeamSlot = 15; // signed byte
constexpr uint32_t kPlayerRow = 17;           // signed byte: row of the entry's table
constexpr uint32_t kPlayerAi = 3328;          // word: AI record
constexpr uint32_t kTeamFocus = 776;          // word: number of the team's focus player (by its uses)
constexpr uint32_t kTeamWord784 = 784;
constexpr uint32_t kAiMode = 28;              // word
constexpr uint32_t kAiRating = 148;           // float
constexpr uint32_t kAiByte168 = 168, kAiByte169 = 169;
constexpr uint32_t kAiStateFlags = 180;       // word: bits 5 and 6 let code 4 test further
constexpr uint32_t kAiHeadingA = 244, kAiHeadingB = 680;   // words: binary angles
constexpr uint32_t kAiRange = 544;            // float
constexpr uint32_t kAiEntry = 628;            // word: the AI record's action entry

constexpr uint8_t kSelectorNone = 17;
constexpr int32_t kNoEntry = -1;
constexpr int32_t kMinFramesAhead = 40;
constexpr uint32_t kHeadingGap = 24575;
constexpr float kRangeLimit = 4.5f;
constexpr uint8_t kEntryFlagReady = 7;
constexpr int32_t kAiModeThree = 3;

int32_t player_byte(uint32_t player, uint32_t offset) { return load<int8_t>(player + offset); }

}  // namespace

// ai_option_gate: see the file comment. `code` and `time` are the two stack arguments (the option's code and
// the frame it would be played at, relative to the world's ring counter).
int32_t option_gate(ContextPointer context, uint32_t slot, uint32_t player, uint32_t option, uint32_t side) {
    const uint32_t code = stack_argument<uint8_t>(0);
    const uint32_t time = stack_argument<uint32_t>(1);
    SavedMacl savedMacl;
    // r8-r13, pr, macl and 12 bytes of locals.
    GuestFrame frame(44);

    const auto context_word = [&](uint32_t offset) { return load<uint32_t>(context.address + offset); };
    const auto world = [&]() { return context_word(kContextWorld); };
    const auto team = [&](uint32_t slotOffset) {
        return context_word(kContextTeams + 4 * static_cast<uint32_t>(player_byte(player, slotOffset)));
    };
    const auto peek = [&](uint32_t offset) { return call_game<int32_t>(kQueuePeek, world(), offset); };
    const int32_t number = player_byte(player, kPlayerNumber);

    const int32_t targetFrame = static_cast<int32_t>(load<uint32_t>(world() + kWorldRingCounter) + time);
    const uint32_t selector = load<uint8_t>(option + kOptionSelector);
    const int32_t optionId = load<int32_t>(option + kOptionId);

    // The ball's owner: no selector, and no option while queue A is ahead with a positive value at the frame.
    if (load<int32_t>(world() + kWorldOwner) == number) {
        if (selector == kSelectorNone) return 0;
        const uint32_t ownerWorld = world();
        if (load<uint8_t>(ownerWorld + kWorldQueueHeld) == 0 &&
            call_game<int32_t>(kQueuePeek, ownerWorld, 0u) > targetFrame) {
            // mul.l: the product stays in MACL for the calls below (restored on return).
            const uint32_t entry = world() + kWorldQueueEntries +
                                   multiply_32(kQueueEntrySize, static_cast<uint32_t>(targetFrame) & kQueueEntryMask);
            if (load<float>(entry + kQueueEntryValue) > 0.0f) return 0;
        }
    }

    // Options 278 and 280 need the AI record's two headings at least 24575 apart.
    if (optionId == 278 || optionId == 280) {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        const int32_t gap =
            static_cast<int16_t>(load<uint32_t>(ai + kAiHeadingA) - load<uint32_t>(ai + kAiHeadingB));
        const uint32_t size = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
        if (!(static_cast<int32_t>(size) >= static_cast<int32_t>(kHeadingGap))) return 0;
    }
    if (optionId == 76) return 0;
    if (optionId == 83) return 0;

    if (load<int32_t>(team(kPlayerTeamSlot) + kTeamFocus) != number) {
        if (load<int8_t>(world() + kWorldFlag14680) == 1 && selector == kSelectorNone) return 0;
    }

    // Entries 332..334: the option's row value must stay below the entry's.
    const uint32_t entry = load<uint32_t>(slot + kSlotEntry);
    const int32_t entryId = load<int32_t>(entry);
    if (entryId >= 332 && !(entryId > 334)) {
        const uint32_t row = kRowSize * static_cast<uint32_t>(player_byte(player, kPlayerRow));
        const float entryValue = load<float>(load<uint32_t>(slot + kSlotEntry) + kEntryRows + row + kRowValue);
        const float optionValue = load<float>(option + kEntryRows + row + kRowValue);
        if (!(entryValue > optionValue)) return 0;
    }

    {
        const uint32_t w = world();
        const uint32_t optionSelector = load<uint8_t>(load<uint32_t>(w + kWorldOptionRecord) + kOptionSelector);
        if (optionSelector == kSelectorNone ||
            (load<int32_t>(w + kWorldOwner) == number && load<int8_t>(w + kWorldFlag15504) == 1)) {
            const uint32_t table = context_word(kContextOptionTable);
            const uint32_t record = load<uint32_t>(table + 4 * static_cast<uint32_t>(optionId));
            const int32_t kind = load<int32_t>(record + kOptionKind);
            if (kind != 16 && kind != 12) return 0;
        }
    }

    if (selector == 8) return 0;
    if (selector == 7) return 0;

    if (load<int32_t>(load<uint32_t>(player + kPlayerAi) + kAiMode) == kAiModeThree) {
        const uint32_t ownTeam = team(kPlayerTeamSlot);
        if (load<int32_t>(ownTeam + kTeamFocus) == number) {
            if (optionId == 336) return 0;
            if (optionId == 337) return 0;
            if (!(load<uint32_t>(ownTeam + kTeamWord784) > 2u) && selector == kSelectorNone) return 0;
        }
    }

    // Options flagged in bit 0 are not taken too early, nor past the end of queue A.
    const auto flagged = [&]() { return (load<int8_t>(option + kOptionFlags) & 1) == 1; };
    if (!(targetFrame >= kMinFramesAhead) && flagged()) return 0;
    if (flagged() && load<int32_t>(world() + kWorldQueueEnd) >= targetFrame) {
        if (load<int32_t>(world() + kWorldQueueMark) == 0) {
            if (peek(0u) != kNoEntry && !(peek(0u) >= targetFrame)) return 0;
        } else if (load<int32_t>(world() + kWorldQueueCursor) > load<int32_t>(world() + kWorldQueueMark)) {
            const uint32_t markWorld = world();
            const uint32_t next = load<uint32_t>(markWorld + kWorldQueueMark) + 1;
            if (!(call_game<int32_t>(kQueuePeek, markWorld, next) >= targetFrame)) return 0;
        }
    }

    const uint32_t slotCode = load<uint8_t>(slot + kSlotCode);
    if (slotCode == 66 || slotCode == 70) {
        if (peek(0u) != kNoEntry && !(peek(0u) >= targetFrame)) return 0;
    }

    if (code == 9 || code == 5) {
        const uint32_t sideByte = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(side)));
        if (call_game<int32_t>(kAngleGate, slot, player, option, sideByte) == 0) {
            return 0;
        }
    }

    // The original leaves the range limit in fr4, which later stages of its callers read.
    g_cpu.fr.f[4] = kRangeLimit;
    const auto focus_ai = [&]() {
        const uint32_t focus = load<uint32_t>(team(kPlayerOtherTeamSlot) + kTeamFocus);
        return load<uint32_t>(context_word(kContextPlayers + 4 * focus) + kPlayerAi);
    };
    const auto entry_ready = [](uint32_t entryAddress) {
        return load<uint8_t>(entryAddress + kEntryFlag18) == kEntryFlagReady;
    };

    if (code == 5) {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        const uint32_t focusAi = focus_ai();
        if (!(kRangeLimit > load<float>(ai + kAiRange))) return 1;
        if (!entry_ready(load<uint32_t>(slot + kSlotEntry))) return 1;
        if (!(kRangeLimit > load<float>(focusAi + kAiRange))) return 1;
        if (!entry_ready(load<uint32_t>(focusAi + kAiEntry))) return 1;
        if (!(load<float>(ai + kAiRating) > load<float>(focusAi + kAiRating))) return 1;
        const uint32_t own169 = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ai + kAiByte169)));
        const uint32_t focus169 = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(focusAi + kAiByte169)));
        if (!(own169 > focus169)) return 1;
        if (load<uint8_t>(slot + kSlotCode) == 76) return 0;
        return load<uint8_t>(slot + kSlotCode) == 75 ? 0 : 1;
    }
    if (code == 4) {
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        if ((load<uint32_t>(ai + kAiStateFlags) & 0x60) == 0) return 1;
        const uint32_t focusAi = focus_ai();
        if (!(kRangeLimit > load<float>(ai + kAiRange))) return 1;
        if (!entry_ready(load<uint32_t>(slot + kSlotEntry))) return 1;
        if (!(kRangeLimit > load<float>(focusAi + kAiRange))) return 1;
        if (!entry_ready(load<uint32_t>(focusAi + kAiEntry))) return 1;
        if (static_cast<int32_t>(load<uint8_t>(ai + kAiByte168)) > 1) return 1;
        if (load<uint8_t>(slot + kSlotCode) == 59) return 1;
        if (load<uint8_t>(slot + kSlotCode) == 60) return 1;
        return 0;
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05CAF4, ai_option_gate, game::player::option_gate)
