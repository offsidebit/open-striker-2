// Whether the two sides' role masks overlap the context's mask words: a small verdict (0, 1 or 2) read by the AI.
// The context (r14) is a ContextPointer; its fields are named by offset.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRoleTable = 0x0C192EC8;   // 44-byte rows; the words at +8, +12, +16 are role masks
constexpr uint32_t kRoleSize = 44;
constexpr uint32_t kRoleMaskA = 8, kRoleMaskB = 12, kRoleMaskC = 16;

constexpr uint32_t kContextPair = 12;     // word: record whose bytes +60 and +96 gate the two cases
constexpr uint32_t kContextControl = 8;   // word: record whose word +120 selects the side order
constexpr uint32_t kContextSides = 92;    // two words: side records whose first word indexes the role table
constexpr uint32_t kContextMaskA = 60;    // word
constexpr uint32_t kContextMaskB = 68;    // word

constexpr uint32_t kPairFirstGate = 60;   // byte (u8) in the pair record, read at +36 + 24 = +60
constexpr uint32_t kPairSecondGate = 96;  // byte (u8) in the pair record, read at +36 + 60 = +96
constexpr uint32_t kControlOrder = 120;   // word

// True when `mask` meets any of the three role masks of the role row used by `side`.
bool meets_role(uint32_t side, uint32_t mask) {
    const uint32_t row = kRoleTable + kRoleSize * load<uint32_t>(side);
    return (mask & load<uint32_t>(row + kRoleMaskA)) != 0 || (mask & load<uint32_t>(row + kRoleMaskB)) != 0 ||
           (mask & load<uint32_t>(row + kRoleMaskC)) != 0;
}

}  // namespace

// ai_role_overlap @0C0655C8: verdict from the role masks of the two side records against the context's two mask
// words: 2 when the second mask word meets the role of the side(s) taking part, otherwise 1 when the first mask
// word does, else 0. The two gate bytes of the pair record choose which sides take part: both gates set uses the
// side picked by `order` (side A when the control word +120 is non-zero, side B when it is zero), only the first
// gate uses side A, otherwise side B counts when the second gate is set.
int32_t role_overlap(ContextPointer context) {
    constexpr int32_t kNever = -2;
    SavedMacl saved_macl;
    GuestFrame frame(48);  // four saved registers, MACL and five local words

    const uint32_t pair = load<uint32_t>(context.address + kContextPair);
    const uint32_t gate_first = load<uint8_t>(pair + kPairFirstGate);
    const uint32_t gate_second = load<uint8_t>(pair + kPairSecondGate);
    const uint32_t side_a = load<uint32_t>(context.address + kContextSides);
    const uint32_t side_b = load<uint32_t>(context.address + kContextSides + 4);
    const uint32_t control = load<uint32_t>(context.address + kContextControl);
    const int32_t order = load<uint32_t>(control + kControlOrder) == 0 ? 1 : 0;
    const uint32_t mask_a = load<uint32_t>(context.address + kContextMaskA);
    const uint32_t mask_b = load<uint32_t>(context.address + kContextMaskB);

    const bool a_first = meets_role(side_a, mask_a);
    const bool b_first = meets_role(side_b, mask_a);
    const bool a_second = meets_role(side_a, mask_b);
    const bool b_second = meets_role(side_b, mask_b);

    bool first_hit;
    bool second_hit;
    if (gate_first != 0 && gate_second != 0 && order != kNever) {
        first_hit = (order == 0 && a_first) || (order == 1 && b_first);
        second_hit = (order == 0 && a_second) || (order == 1 && b_second);
    } else if (gate_first != 0) {
        first_hit = a_first;
        second_hit = a_second;
    } else {
        first_hit = gate_second != 0 && b_first;
        second_hit = gate_second != 0 && b_second;
    }
    return second_hit ? 2 : (first_hit ? 1 : 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0655C8, ai_role_overlap, game::player::role_overlap)
