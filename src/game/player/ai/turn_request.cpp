// Recording a turn request in the shared record.
#include <cstdint>
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/ai/game_float.h"
#include "player/player.h"

namespace vs2::game::player {
// Records the turn request: copies the word at +160 to +172, clears +168, mirrors it into the shared record the global
// pointer 0x0C2E4970 holds (word +8 = 0, word +12 = the copied value) and stores the two signed 16-bit values
// `first` and `second`, scaled by 2*pi/65536 (9.587e-5), as floats at +16 and +20 of that shared record.
void set_turn_request(uint32_t record, int32_t second, int32_t first) {
    camera::CameraRecord& cam = camera::camera_record(record);
    constexpr uint32_t kSharedPointer = 0x0C2E4970;
    const float radians_per_unit = game_float(0x38C90FDA);
    const auto signed_half = [](int32_t value) {
        // Mirrors the original's "negate, keep 16 bits, negate" for negative values.
        if (value >= 0) return static_cast<int32_t>(static_cast<uint32_t>(value) & 0xFFFF);
        const uint32_t magnitude = (0u - static_cast<uint32_t>(value)) & 0xFFFF;
        return static_cast<int32_t>(0u - magnitude);
    };
    const uint32_t previous = cam.turnTimer;
    cam.lastTurnTick = previous;
    cam.turnTick = 0;
    store<uint32_t>(load<uint32_t>(kSharedPointer) + 8, 0);
    const uint32_t copied = cam.lastTurnTick;
    store<uint32_t>(load<uint32_t>(kSharedPointer) + 12, copied);
    store<float>(load<uint32_t>(kSharedPointer) + 16, static_cast<float>(signed_half(first)) * radians_per_unit);
    store<float>(load<uint32_t>(kSharedPointer) + 20, static_cast<float>(signed_half(second)) * radians_per_unit);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0793E0, ai_set_turn_request, game::player::set_turn_request)
