// Refresh of a team record after its settings changed: either a full refresh or one limited to the parts whose
// current and previous values differ.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFullRefresh = 0x0C0FDD30;     // team_setup_formation(team)
constexpr uint32_t kPartialRefresh = 0x0C0FEA78;  // sub_0c0fea78(team, mask of changed parts)

// Team record fields: pairs of current/previous values.
constexpr uint32_t kForceFull = 176;     // word: 1 = refresh everything
constexpr uint32_t kFlag4 = 172;         // word: 1 sets mask bit 4
constexpr uint32_t kByteA = 628, kByteB = 629;  // s8 pair -> bit 32
constexpr uint32_t kWordA = 636, kWordB = 632;  // word pair -> bit 64
constexpr uint32_t kListA = 604, kListB = 584;  // word lists compared at +4..+12 -> bit 16
constexpr uint32_t kListC = 572, kListD = 560;  // word lists compared at +0..+8 -> bit 8

// World record: two mode bytes.
constexpr uint32_t kWorldMode = 0, kWorldPreviousMode = 1;

// True when the word lists at `a` and `b` differ in any word from `first` up to (not including) `end`.
bool lists_differ(uint32_t team, uint32_t a, uint32_t b, uint32_t first, uint32_t end) {
    uint32_t offset = first;
    do {
        if (load<uint32_t>(team + a + offset) != load<uint32_t>(team + b + offset)) return true;
        offset += 4;
    } while (offset < end);
    return false;
}

}  // namespace

// A full refresh when the team asks for one (+176 == 1) or the world's mode byte changed to 2; otherwise a partial
// one with a mask of what changed (4: flag +172, 32: bytes +628/+629, 64: words +636/+632, 16: words +608..+616 vs
// +588..+596, 8: words +572..+580 vs +560..+568). Both are tail jumps in the original.
void team_refresh_changes(uint32_t team, ContextPointer context) {
    const MatchContext ctx(context);
    if (load<uint32_t>(team + kForceFull) != 1) {
        const uint32_t world = ctx.world();
        const bool modeChanged = load<int8_t>(world + kWorldPreviousMode) != load<int8_t>(world + kWorldMode) &&
                                 load<int8_t>(ctx.world() + kWorldMode) == 2;
        if (!modeChanged) {
            uint32_t mask = load<uint32_t>(team + kFlag4) == 1 ? 4u : 0u;
            if (load<int8_t>(team + kByteA) != load<int8_t>(team + kByteB)) mask |= 32;
            if (load<uint32_t>(team + kWordA) != load<uint32_t>(team + kWordB)) mask |= 64;
            if (lists_differ(team, kListA, kListB, 4, 16)) mask |= 16;
            if (lists_differ(team, kListC, kListD, 0, 12)) mask |= 8;
            tail_call_game<void>(kPartialRefresh, team, mask);
            return;
        }
    }
    tail_call_game<void>(kFullRefresh, team);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FF846, team_refresh_changes, game::player::team_refresh_changes)
