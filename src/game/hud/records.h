// Record views of the HUD rewrites. Offsets are bytes from the start of the record in game memory.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::hud {

// A layout entry (6 bytes, see power_gauge.cpp): the raw width - 1 at +4 and height - 1 at +5. The HUD code
// uses the raw bytes as the original does.
class LayoutEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t width() const { return load<uint8_t>(at(4)); }
    uint32_t height() const { return load<uint8_t>(at(5)); }
    int32_t width_signed() const { return load<int8_t>(at(4)); }
    int32_t height_signed() const { return load<int8_t>(at(5)); }
};

// A sprite placed by the sprite-layer allocator.
class PlacedSprite : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float scale_x() const { return load<float>(at(16)); }
    void set_scale_x(float v) const { store<float>(at(16), v); }
    float scale_y() const { return load<float>(at(20)); }
    void set_scale_y(float v) const { store<float>(at(20), v); }
    uint32_t flags() const { return load<uint32_t>(at(52)); }
    void set_flags(uint32_t v) const { store<uint32_t>(at(52), v); }
};

// The match state record the controller's +0x34 designates (see match/match_record.h).
class HudMatchState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t phase() const { return load<int16_t>(at(0x04)); }         // mode/phase halfword
    int32_t strip_mode() const { return load<int16_t>(at(0x12)); }    // halfword: whether the strip is shown
    int32_t setting_state() const { return load<int16_t>(at(0x08)); }  // halfword: settings panel state
    int32_t substate() const { return load<int16_t>(at(0x10)); }
    int32_t frames() const { return load<int32_t>(at(0x1C)); }
    int32_t timer() const { return load<int32_t>(at(0x20)); }
    uint32_t display_flags() const { return load<uint32_t>(at(0x2C)); }
};

// The world record the controller's +4 designates.
class HudWorld : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t goal_side() const { return load<uint32_t>(at(0x39A0)); }
};

// The controller's world pointer (+4).
class HudContext : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t world() const { return load<uint32_t>(at(4)); }
};

// Two signed score bytes of the match record: the first side at +50, the second at +86.
class ScoreBytes : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int8_t first() const { return load<int8_t>(at(50)); }
    int8_t second() const { return load<int8_t>(at(86)); }
};

}  // namespace vs2::game::hud
