// Flag words of the context's slot table. The context (r14) is a ContextPointer; its word at +0x0C addresses a table
// of 36-byte slot entries that starts 36 bytes in, with a flag word at +28 of each entry.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextSlotTable = 12;  // context word: slot table
constexpr uint32_t kFirstSlot = 36;         // the entries start after one entry-sized header
constexpr uint32_t kSlotStride = 36;
constexpr uint32_t kSlotFlags = 28;         // word: flag bits

}  // namespace

// Bit 0 of the flag word of slot `slot`.
int32_t slot_flag_bit0(uint32_t slot, ContextPointer context) {
    const uint32_t table = load<uint32_t>(context.address + kContextSlotTable);
    const uint32_t entry = table + kFirstSlot + slot * kSlotStride;
    return static_cast<int32_t>(load<uint32_t>(entry + kSlotFlags) & 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0ABB30, player_get_flag_bit0, game::player::slot_flag_bit0)
