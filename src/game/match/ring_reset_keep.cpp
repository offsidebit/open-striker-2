// Resetting the match ring (the world record's event and sample ring) while keeping two of its event words.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kResetAll = 0x0C073450;        // match_ring_reset_all(ring)
constexpr uint32_t kInitEntry = 0x0C072084;       // match_event_init_entry(ring; x, y, z)
constexpr uint32_t kRestartSamples = 0x0C072ABC;  // match_ring_restart_samples(ring)
constexpr uint32_t kGoalNetReset = 0x0C0CB07C;    // goal_net_reset()

constexpr uint32_t kKeptWordA = 0x39A0;           // event words the reset sets to -2
constexpr uint32_t kKeptWordB = 0x39A4;

}  // namespace

// match_ring_reset_keep_event_words @0C070ED6: resets the ring, puts the two event words back (the original
// writes the pair twice), starts the current entry at (x, y, z) and restarts the samples; ends with a tail call of
// goal_net_reset. It keeps the point with single float moves; its one caller (player_apply_pose_xform, not in the
// FPU-mode audit) switches FPSCR.SZ only in pairs before the call, so it is entered with SZ = 0 as well.
void ring_reset_keep_event_words(uint32_t ring, float x, float y, float z) {
    gfx::vector_unit::require_single_moves("match_ring_reset_keep_event_words");
    {
        GuestFrame frame(28);   // three registers, pr and the point at frame[0..8]
        store<float>(frame[0], x);
        store<float>(frame[4], y);
        store<float>(frame[8], z);
        const uint32_t keptA = load<uint32_t>(ring + kKeptWordA);
        const uint32_t keptB = load<uint32_t>(ring + kKeptWordB);
        call_game(kResetAll, ring);
        for (int pass = 0; pass < 2; ++pass) {
            store<uint32_t>(ring + kKeptWordA, keptA);
            store<uint32_t>(ring + kKeptWordB, keptB);
        }
        call_game(kInitEntry, ring, load<float>(frame[0]), load<float>(frame[4]), load<float>(frame[8]));
        call_game(kRestartSamples, ring);
    }
    tail_call_game(kGoalNetReset);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C070ED6, match_ring_reset_keep_event_words, game::match::ring_reset_keep_event_words)
