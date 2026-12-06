// Entry 0 of the transform-mode jump table of engine_dispatch_mode_bits (0C048C68): the dispatcher packs bits
// 0x2A of r4 into a byte offset (0..28) and jumps (braf) to 0C048C7A + offset. With none of the bits set it lands on
// entry 0, which branches straight to the table's shared rts (0C048F58): nothing is transformed and every register
// is left as the dispatcher set it.
#include "abi.h"

namespace vs2::game::gfx {

void transform_mode_none() {}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C048C7A, sub_0c048c7a, game::gfx::transform_mode_none)
