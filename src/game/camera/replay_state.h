// The replay camera's own globals, as host records mirrored to their guest homes (bridge.h). Only the camera code
// writes them; their guest copies are read by nothing else but the generated originals of the same functions.
//   - the clock path's saved view (0C2854A8 position, 0C2854B4 look-at): the start of a blend (clock_path.cpp);
//   - the walk of shot 53 (0C2854A0 x, 0C2854A4 z, 0C193210 steps taken) (replay_frame.cpp);
//   - the offside view of shot 53 (0C2854C0 x, 0C2854C4 z, 0C1932D4 frames held) and the result title's sprite
//     (0C19320C) (replay_director.cpp).
#pragma once
#include <cstdint>

#include "camera/bridge.h"

namespace vs2::game::camera {

struct SavedViewBlock {
    MirroredArray<float, 3, 0x0C2854A8> position;
    MirroredArray<float, 3, 0x0C2854B4> lookAt;
    void pull() {
        position.pull();
        lookAt.pull();
    }
    const char* drifted() const {
        if (position.drifted()) return "position";
        if (lookAt.drifted()) return "look-at";
        return nullptr;
    }
};

struct WalkBlock {
    Mirrored<float, 0x0C2854A0> x;
    Mirrored<float, 0x0C2854A4> z;
    Mirrored<int32_t, 0x0C193210> steps;
    void pull() {
        x.pull();
        z.pull();
        steps.pull();
    }
    const char* drifted() const {
        if (x.drifted()) return "x";
        if (z.drifted()) return "z";
        if (steps.drifted()) return "steps";
        return nullptr;
    }
};

struct OffsideBlock {
    Mirrored<float, 0x0C2854C0> x;
    Mirrored<float, 0x0C2854C4> z;
    Mirrored<int32_t, 0x0C1932D4> framesHeld;
    Mirrored<uint32_t, 0x0C19320C> titleSprite;
    void pull() {
        x.pull();
        z.pull();
        framesHeld.pull();
        titleSprite.pull();
    }
    const char* drifted() const {
        if (x.drifted()) return "x";
        if (z.drifted()) return "z";
        if (framesHeld.drifted()) return "frames held";
        if (titleSprite.drifted()) return "title sprite";
        return nullptr;
    }
};

// The blocks, ready for the bridged function `who` (bridge_enter).
SavedViewBlock& saved_view_block(const char* who);
WalkBlock& walk_block(const char* who);
OffsideBlock& offside_block(const char* who);

}  // namespace vs2::game::camera
