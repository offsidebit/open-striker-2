// The stadium's own fixed records, as host blocks mirrored to their guest homes (bridge.h).
//
//   - The section-in-view flags (0C2E4508, 54 words; 1 = the stand section is in view): written each frame by the
//     stand drawers (stand_sections.cpp, stand_rings.cpp, stand_pairs.cpp) and read by them, by the stadium frame
//     dispatch and the scaled section models. Read in guest memory by code outside the stadium: the effect frame
//     (gfx/effect_frame.cpp) and the board number drawers (board_numbers.cpp, board_models_26361.cpp). Written outside
//     the stadium by player_init_table (player/player_table.cpp), which clears all 54 words with its tables: the
//     block is therefore read back at the first entry of every frame (bridge_enter_per_frame).
//   - The pull-back vector of stadium_section_visible (0C19A2C8, three floats): +0 and +4 are constant data, +8 is
//     written for each sphere tested. Nothing else references it.
#pragma once
#include <cstdint>

#include "bridge.h"

namespace vs2::game::stadium {

struct SectionFlags {
    static constexpr int kWords = 54;
    static constexpr int32_t kInView = 1;
    MirroredArray<int32_t, kWords, 0x0C2E4508> words;

    // An index past the table reaches whatever follows it in guest memory, as the original's would.
    int32_t get(uint32_t index) const {
        return index < kWords ? words.get(static_cast<int>(index)) : load<int32_t>(words.kAddress + 4 * index);
    }
    bool in_view(uint32_t index) const { return get(index) == kInView; }
    void set(uint32_t index, int32_t value) {
        if (index < kWords)
            words.set(static_cast<int>(index), value);
        else
            store<int32_t>(words.kAddress + 4 * index, value);
    }

    void pull() { words.pull(); }
    const char* drifted() const { return words.drifted() ? "flags" : nullptr; }
};

struct PullBack {
    MirroredArray<float, 3, 0x0C19A2C8> xyz;
    void pull() { xyz.pull(); }
    const char* drifted() const { return xyz.drifted() ? "vector" : nullptr; }
};

// The blocks, ready for the bridged function `who`.
SectionFlags& section_flags(const char* who);
PullBack& pull_back(const char* who);

}  // namespace vs2::game::stadium
