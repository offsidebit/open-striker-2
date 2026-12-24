// syTmrInit (the Katana SDK's system timer): sets up TMU channel 0 as a free-running down-counter.
#include "abi.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kTimerOutputControl = 0xFFD80000;  // TOCR (byte)
constexpr uint32_t kTimerStart = 0xFFD80004;          // TSTR (byte): bit 0 runs channel 0
constexpr uint32_t kTimerConstant0 = 0xFFD80008;      // TCOR0
constexpr uint32_t kTimerControl0 = 0xFFD80010;       // TCR0 (word)
constexpr uint32_t kPeripheralClockBy64 = 2;          // TCR0.TPSC

}  // namespace

// Stops channel 0, selects Pphi/64 with no interrupt, loads 0xFFFFFFFF into the constant and the count (TCNT0, 12
// bytes past TOCR) and starts it again. Bound at register level: it leaves r0..r5 as the original does.
void init_system_timer(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[2] = kTimerOutputControl;
    r[3] = 0;
    bus::store<uint8_t>(kTimerOutputControl, 0);
    r[4] = kTimerStart;
    r[0] = static_cast<uint32_t>(bus::load<int8_t>(kTimerStart)) & 0xFE;
    bus::store<uint8_t>(kTimerStart, static_cast<uint8_t>(r[0]));
    r[1] = kTimerControl0;
    r[3] = kPeripheralClockBy64;
    bus::store<uint16_t>(kTimerControl0, kPeripheralClockBy64);
    r[3] = kTimerConstant0;
    r[5] = 0xFFFFFFFF;
    bus::store<uint32_t>(kTimerConstant0, r[5]);
    r[2] += 12;
    bus::store<uint32_t>(r[2], r[5]);
    r[0] = static_cast<uint32_t>(bus::load<int8_t>(kTimerStart)) | 1;
    bus::store<uint8_t>(kTimerStart, static_cast<uint8_t>(r[0]));
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C052254, syTmrInit, game::sdk::init_system_timer)
