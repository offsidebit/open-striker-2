// Resetting a slot array through util_clear_slots.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kClearSlots = 0x0C0CC0AC;  // util_clear_slots(slots)

// The original also fills a local table of 2 x 33 six-float entries {0, 0, 0, 0, 0, 1} on its
// stack, which nothing reads. It is filled here too, so the stack below the caller holds the
// same leftover words afterwards (some functions read stack words they never wrote).
constexpr uint32_t kLocalTableBytes = 1584;
constexpr int kLocalRows = 33, kLocalColumns = 2;
constexpr uint32_t kLocalEntryBytes = 24;

}  // namespace

void util_reset_slots(uint32_t slots) {
    GuestFrame frame(24 + kLocalTableBytes);  // five saved registers, pr and the table
    for (int row = 0; row < kLocalRows; ++row) {
        for (int column = 0; column < kLocalColumns; ++column) {
            const uint32_t entry = frame[0] + kLocalEntryBytes * static_cast<uint32_t>(row + kLocalRows * column);
            store<float>(entry + 16, 0.0f);
            store<float>(entry + 12, 0.0f);
            store<float>(entry + 8, 0.0f);
            store<float>(entry + 4, 0.0f);
            store<float>(entry + 0, 0.0f);
            store<float>(entry + 20, 1.0f);
        }
    }
    call_game(kClearSlots, slots);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0CBF40, util_reset_slots, game::engine::util_reset_slots)
