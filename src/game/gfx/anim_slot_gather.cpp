// The last step of anim_slot_start (anim_slots.cpp): the slot's model points are gathered into its point records,
// then reset to the kind's base pose and copied to their targets.
#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// engine_gather_model_points(slot, the slot's point records (+12), its point count (+4)), then continues into
// anim_slot_reset_points(slot).
void anim_slot_gather_points(uint32_t slot) {
    const AnimSlot record(slot);
    {
        GuestFrame frame(8);   // saved r13 and pr
        call::engine_gather_model_points(slot, record.points(), record.point_count());
    }
    call::anim_slot_reset_points.tail(slot);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0CB150, anim_slot_gather_points, game::gfx::anim_slot_gather_points)
