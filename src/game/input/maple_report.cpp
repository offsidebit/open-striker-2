// The Maple driver's error report: a printf-style message (format and arguments on the stack) formatted into a
// buffer and handed to a hook, both only while reporting is enabled in the driver's context.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kReportEnabled = 4296;         // context word: nonzero while reports are made
constexpr uint32_t kFormat = 0x0C03CE80;          // vsprintf-like (buffer, format, arguments)
constexpr uint32_t kReportBuffer = 0x0C1BEFC8;
constexpr uint32_t kReportHook = 0x0C18AB38;      // word: hook(buffer), 0 when none

}  // namespace

// maple_device_entry_or_null @0C03D820: report(format, ...) with every argument on the stack (the caller pushes
// them; the format is the fifth-argument word). When reporting is enabled, formats the message into 0C1BEFC8 with
// the arguments that follow the format and passes the buffer to the hook at 0C18AB38 if one is set.
void maple_report() {
    const uint32_t format = stack_argument(0);
    GuestFrame frame(8);   // r14 and pr
    const uint32_t enabled = load<uint32_t>(MapleContext::current().address() + kReportEnabled);
    if (enabled == 0) return;
    // The argument list starts after the format word (the original rounds that address up when it is unaligned).
    const uint32_t arguments = (frame[12] & 3) != 0 ? frame[16] : frame[12];
    call_game(kFormat, kReportBuffer, format, arguments);
    const uint32_t hook = load<uint32_t>(kReportHook);
    if (hook == 0) return;
    const LentRegister held(14, hook);   // the original calls the hook through r14
    call_game(hook, kReportBuffer);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D820, maple_device_entry_or_null, game::input::maple_report)
