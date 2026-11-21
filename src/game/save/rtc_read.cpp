// Reading the real-time clock: a three-times-confirmed seconds counter and the date fields.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kReadRawSeconds = 0x0C023BB4;  // (destination of one word) -> 0 on success
constexpr uint32_t kGetDateTime = 0x0C023806;     // (destination of the date struct)

constexpr uint32_t kRequiredAgreements = 3;
constexpr uint32_t kFrameBytes = 32;  // five saved registers, return address, two locals
constexpr int32_t kFailed = -1;

}  // namespace

// Reads the clock until the same seconds value has been seen on three consecutive reads (a read that fails
// or differs restarts the count; the stored previous value is kept across a restart). The first value is
// obtained by retrying until a read succeeds.
uint32_t rtc_read_consensus() {
    GuestFrame frame(kFrameBytes);
    const uint32_t latest = frame[0];
    const uint32_t previous = frame[4];

    bool have_first = false;
    while (!have_first) {
        have_first = call_game<uint32_t>(kReadRawSeconds, previous) == 0;
    }
    if (!have_first) return static_cast<uint32_t>(kFailed);  // cannot be reached: the loop only ends on success

    bool agreed = false;
    while (!agreed) {
        uint32_t agreements = 0;
        while (call_game<uint32_t>(kReadRawSeconds, latest) == 0 &&
               load<uint32_t>(previous) == load<uint32_t>(latest)) {
            ++agreements;
            store<uint32_t>(previous, load<uint32_t>(latest));
            if (agreements >= kRequiredAgreements) break;
        }
        agreed = agreements == kRequiredAgreements;
    }
    return load<uint32_t>(latest);
}

// Date struct filled by the clock reader (12 bytes); the fields copied here are the year halfword at +0 and
// six bytes from +2 to +7.
void rtc_read_fields(uint32_t out) {
    GuestFrame frame(20);  // saved register, return address and the 12-byte struct
    call_game<uint32_t>(kGetDateTime, frame[0]);
    store<int16_t>(out, load<int16_t>(frame[0]));
    // Offset 6 is copied twice, as in the original.
    constexpr uint32_t kByteOffsets[] = {2, 3, 4, 5, 6, 6, 7};
    for (const uint32_t offset : kByteOffsets) {
        store<uint8_t>(out + offset, load<uint8_t>(frame[offset]));
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C023B48, rtc_read_consensus, game::save::rtc_read_consensus)
VS2_GAME_FUNCTION(0x0C1222CA, rtc_read_fields, game::save::rtc_read_fields)
