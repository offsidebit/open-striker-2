// Starting operations on a VMU slot (records at 0C1B2550). Each starter refuses (-1) while the slot's busy flag
// is set; otherwise it stores the operation code and its parameters in the slot, which the VMU code then works
// through. (The generated code of this area was first taken for tile accelerator code; it is VMU code.)
#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotFlag = 0x0C032C38;        // vmu_get_slot_flag(slot): busy while non-zero
constexpr uint32_t kSetOperation = 0x0C032C48;    // vmu_set_slot_operation(slot, code)
constexpr uint32_t kSetParameters = 0x0C032C58;   // vmu_set_slot_params(slot, p1, p2, p3, [p4, p5, p6]): sets valid
constexpr uint32_t kSetName = 0x0C032CAC;         // vmu_set_slot_name(slot, name, name)
constexpr int32_t kBusy = -1;

// Calls vmu_set_slot_params with its last three parameters on the stack, as the original pushes them.
void set_parameters(uint32_t slot, uint32_t p1, uint32_t p2, uint32_t p3, uint32_t p4, uint32_t p5, uint32_t p6) {
    GuestFrame stack(12);
    store<uint32_t>(stack[0], p4);
    store<uint32_t>(stack[4], p5);
    store<uint32_t>(stack[8], p6);
    call_game(kSetParameters, slot, p1, p2, p3);
}

}  // namespace

// Starts operation 1 on `slot` (parameters: the slot number and zeros).
int32_t vmu_begin_operation_1(uint32_t slot) {
    constexpr uint32_t kOperation = 1;
    constexpr uint32_t kFrameBytes = 12;   // two saved registers and pr
    GuestFrame frame(kFrameBytes);
    if (call_game<uint32_t>(kSlotFlag, slot) != 0) return kBusy;
    call_game(kSetOperation, slot, kOperation);
    set_parameters(slot, slot, 0, 0, 0, 0, 0);
    return 0;
}

// Runs vmu_slot_next_entry (0C0353B8) on (slot, argument) unless the slot is busy.
int32_t vmu_next_entry_unless_busy(uint32_t slot, uint32_t argument) {
    constexpr uint32_t kTarget = 0x0C0353B8;
    {
        GuestFrame frame(12);   // pr and the two arguments, kept in the frame as in the original
        store<uint32_t>(frame[0], slot);
        store<uint32_t>(frame[4], argument);
        if (call_game<uint32_t>(kSlotFlag, load<uint32_t>(frame[0])) != 0) return kBusy;
    }
    return tail_call_game<int32_t>(kTarget, slot, argument);
}

// Starts operation 11 on `slot` with the name `name` and the parameters `a` and `b`.
int32_t vmu_begin_operation_11(uint32_t slot, uint32_t name, uint32_t a, uint32_t b) {
    constexpr uint32_t kOperation = 11;
    constexpr uint32_t kFrameBytes = 24;   // three saved registers, pr and the two last arguments
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], a);
    store<uint32_t>(frame[4], b);
    if (call_game<uint32_t>(kSlotFlag, slot) != 0) return kBusy;
    call_game(kSetOperation, slot, kOperation);
    set_parameters(slot, slot, name, a, b, 0, 0);
    call_game(kSetName, slot, name, name);
    return 0;
}

// Starts operation 18 on `slot` (parameters: the slot number and zeros).
int32_t vmu_begin_operation_18(uint32_t slot) {
    constexpr uint32_t kOperation = 18;
    constexpr uint32_t kFrameBytes = 12;   // two saved registers and pr
    GuestFrame frame(kFrameBytes);
    if (call_game<uint32_t>(kSlotFlag, slot) != 0) return kBusy;
    call_game(kSetOperation, slot, kOperation);
    set_parameters(slot, slot, 0, 0, 0, 0, 0);
    return 0;
}

// Starts operation 7 on `slot` with the name `name` (parameters: the slot number, the name and zeros).
int32_t vmu_begin_operation_7(uint32_t slot, uint32_t name) {
    constexpr uint32_t kOperation = 7;
    constexpr uint32_t kFrameBytes = 16;   // three saved registers and pr
    GuestFrame frame(kFrameBytes);
    if (call_game<uint32_t>(kSlotFlag, slot) != 0) return kBusy;
    call_game(kSetOperation, slot, kOperation);
    set_parameters(slot, slot, name, 0, 0, 0, 0);
    call_game(kSetName, slot, name, name);
    return 0;
}

// Starts operation 14 on `slot` with the name `name` and the parameters `a`, `b` and `c` (the fifth argument, on
// the caller's stack).
int32_t vmu_begin_operation_14(uint32_t slot, uint32_t name, uint32_t a, uint32_t b) {
    constexpr uint32_t kOperation = 14;
    constexpr uint32_t kFrameBytes = 20;   // two saved registers, pr and the two last arguments
    const uint32_t c = stack_argument(0);
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], a);
    store<uint32_t>(frame[0], b);
    if (call_game<uint32_t>(kSlotFlag, slot) != 0) return kBusy;
    call_game(kSetOperation, slot, kOperation);
    set_parameters(slot, slot, name, a, b, c, 0);
    call_game(kSetName, slot, name, name);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C022A18, vmu_begin_operation_1, game::save::vmu_begin_operation_1)
VS2_GAME_FUNCTION(0x0C023094, vmu_next_entry_unless_busy, game::save::vmu_next_entry_unless_busy)
VS2_GAME_FUNCTION(0x0C023128, vmu_begin_operation_11, game::save::vmu_begin_operation_11)
VS2_GAME_FUNCTION(0x0C022A54, vmu_begin_operation_18, game::save::vmu_begin_operation_18)
VS2_GAME_FUNCTION(0x0C022EB2, vmu_begin_operation_7_with_name, game::save::vmu_begin_operation_7)
VS2_GAME_FUNCTION(0x0C02323C, vmu_begin_operation_14_with_name, game::save::vmu_begin_operation_14)
