// Two byte-for-byte copies of a routine that dispatches on a mode word through a table of function pointers. The
// table is the literal pool right behind each copy (the routine reaches it with `mova`). It holds zeros in the
// shipped binary; gfx_set_clip_planes (gfx/viewport.cpp) fills it with the model drawers.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kArgumentEntry = 20;   // the word passed to the first callee in r5
constexpr uint32_t kMode0Entry = 24, kMode1Entry = 28, kFinalEntry = 32;

// The return addresses of the original's calls (the address after each `jsr` and its delay slot).
struct Returns {
    uint32_t mode0First, mode0Final, mode1First, mode1Final, otherFinal;
};

// `modePointer` points at the mode word: mode 0 calls entry +24, mode 1 entry +28, any mode then entry +32 with the
// argument 1. The original carries the final entry in r14 (set in the delay slot of the first call), so that is what
// the first callee sees there, and r5 holds the argument entry for the first call. The fraction goes to that callee as
// its float argument.
void dispatch(uint32_t modePointer, float fraction, uint32_t table, const Returns& returns) {
    GuestFrame frame(8);   // r14 and pr
    const uint32_t mode = load<uint32_t>(modePointer);
    const uint32_t argument = load<uint32_t>(table + kArgumentEntry);
    const LentRegister lent(14, load<uint32_t>(table + kFinalEntry));
    if (mode == 0 || mode == 1) {
        const uint32_t entry = load<uint32_t>(table + (mode == 0 ? kMode0Entry : kMode1Entry));
        call_game_returning_to(mode == 0 ? returns.mode0First : returns.mode1First, entry, modePointer, argument,
                               fraction);
        call_game_returning_to(mode == 0 ? returns.mode0Final : returns.mode1Final, g_cpu.r[14], 1u);
        return;
    }
    call_game_returning_to(returns.otherFinal, g_cpu.r[14], 1u);
}

}  // namespace

// camera_unused_code_mode_dispatch_through_null_table @0C02BC30 (table at 0C02BC70).
// The drawers in its table take no fraction: they set 1 themselves.
void dispatch_through_null_table(uint32_t modePointer) {
    dispatch(modePointer, 1.0f, 0x0C02BC70, {0x0C02BC48, 0x0C02BC4C, 0x0C02BC5A, 0x0C02BC5E, 0x0C02BC6A});
}

// camera_unused_code_mode_dispatch_through_null_table_duplicate @0C02BCA0 (table at 0C02BCE0).
// The drawers in its table take the fade as their float argument.
void dispatch_through_null_table_duplicate(uint32_t modePointer, float fraction) {
    dispatch(modePointer, fraction, 0x0C02BCE0, {0x0C02BCB8, 0x0C02BCBC, 0x0C02BCCA, 0x0C02BCCE, 0x0C02BCDA});
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C02BC30, camera_unused_code_mode_dispatch_through_null_table, game::camera::dispatch_through_null_table)
VS2_GAME_FUNCTION(0x0C02BCA0, camera_unused_code_mode_dispatch_through_null_table_duplicate,
                  game::camera::dispatch_through_null_table_duplicate)
