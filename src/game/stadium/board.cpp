// The stadium board: picks one byte of a board table and stores it into the record the controller's
// +32 designates.
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kRandomNext = 0x0C027580;       // rand_next(): 15-bit value
constexpr uint32_t kRandomSeed = 0x0C0275C0;       // rand_seed(seed)
constexpr uint32_t kStoreByteIfChanged = 0x0C0F9532;  // util_store_byte_if_changed(record, value)
constexpr uint32_t kBoardTable = 0x0C19A2A0;       // 8-byte entries indexed by the board
constexpr uint32_t kEntryCount = 0;                // entry: s8 number of choices
constexpr uint32_t kEntryChoices = 4;              // entry: u32 address of the choice bytes
constexpr uint32_t kEntrySize = 8;
constexpr uint32_t kMatchState = 0x34;             // controller: the match state record
constexpr uint32_t kSeedOffset = 44;               // match state: s32 seed
constexpr uint32_t kTargetRecord = 32;             // controller: the record receiving the byte

}  // namespace

// stadium_show_board @0C0FD0C8: `choice` is 0 to pick at random among the board's choices (seeding the
// generator from the match state first) or n to take the n-th (1-based). Both bytes arrive as signed
// bytes. The chosen byte is stored through util_store_byte_if_changed (a tail call).
void show_board(uint32_t /*unused*/, uint32_t board, uint32_t choice, ContextPointer context) {
    uint32_t value;
    {
        GuestFrame frame(20);    // two saved registers, pr and two locals
        const int32_t board_index = static_cast<int8_t>(board);
        const int32_t choice_index = static_cast<int8_t>(choice);
        call_game(kRandomSeed, load<uint32_t>(load<uint32_t>(context.address + kMatchState) + kSeedOffset));
        const uint32_t entry = kBoardTable + static_cast<uint32_t>(board_index) * kEntrySize;
        if (choice_index == 0) {
            const int32_t random = call_game<int32_t>(kRandomNext);
            const int32_t count = load<int8_t>(entry + kEntryCount);
            const int32_t pick = game_mod(random, count);
            value = static_cast<uint32_t>(
                load<int8_t>(load<uint32_t>(entry + kEntryChoices) + static_cast<uint32_t>(pick)));
        } else {
            value = static_cast<uint32_t>(
                load<int8_t>(load<uint32_t>(entry + kEntryChoices) + static_cast<uint32_t>(choice_index - 1)));
        }
    }
    tail_call_game(kStoreByteIfChanged, load<uint32_t>(context.address + kTargetRecord), value);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FD0C8, stadium_show_board, game::stadium::show_board)
