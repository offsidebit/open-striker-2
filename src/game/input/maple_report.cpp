// The Maple driver's error report: a printf-style message (a format and its values) formatted into a
// buffer and handed to a hook, both only while reporting is enabled in the driver's context.
#include <cstdint>
#include <iterator>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kReportEnabled = 4296;         // context word: nonzero while reports are made
constexpr uint32_t kReportBuffer = 0x0C1BEFC8;
constexpr uint32_t kReportHook = 0x0C18AB38;      // word: hook(buffer), 0 when none

}  // namespace

// maple_device_entry_or_null @0C03D820: report(format, ...). When reporting is enabled, formats the message
// into 0C1BEFC8 and passes the buffer to the hook at 0C18AB38 if one is set.
void maple_report(PrintfWords message) {
    const uint32_t enabled = load<uint32_t>(MapleContext::current().address() + kReportEnabled);
    if (enabled == 0) return;
    const GuestFrame values(sizeof message.values);   // the formatter takes the values' address
    for (uint32_t i = 0; i < std::size(message.values); ++i) store<uint32_t>(values[4 * i], message.values[i]);
    call::engine_clear_block_helper(kReportBuffer, message.format, values[0]);
    const uint32_t hook = load<uint32_t>(kReportHook);
    if (hook == 0) return;
    const LentRegister held(14, hook);   // the original calls the hook through r14
    call_game(hook, kReportBuffer);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D820, maple_device_entry_or_null, game::input::maple_report)
