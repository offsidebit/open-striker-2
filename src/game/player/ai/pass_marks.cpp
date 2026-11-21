// Pass-candidate marks of the two teams. Each team record (context +84 + 4 * team) has a byte at +80 that this
// clears or sets for a player: set means "not a candidate". The context (r14) is a ContextPointer whose tables are
// named by offset only.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;         // context word: world record
constexpr uint32_t kContextSlotRecords = 76;  // context: words indexed by a player's slot byte; byte +0 is a team
constexpr uint32_t kContextTeams = 84;        // context: two team record words
constexpr uint32_t kContextHolders = 196;     // context: words indexed by the world's holder index
constexpr uint32_t kWorldHolder = 14528;      // world word: holder index, -2 for none
constexpr int32_t kNoHolder = -2;

constexpr uint32_t kPlayerSide = 12;          // signed byte: side code
constexpr uint32_t kPlayerSlot = 14;          // signed byte: slot index
constexpr uint32_t kTeamLeader = 0;           // team word: a record with a side byte at +12
constexpr uint32_t kTeamMark = 80;            // team byte: the mark
constexpr uint32_t kHolderSlot = 14;          // signed byte of the holder record
constexpr int32_t kMinimumCount = 4;
constexpr int32_t kTeamCount = 2;

}  // namespace

// For each team, the mark is set unless the player's slot belongs to that team, its side differs from the leader's
// and `count` exceeds 4. Even then, with `checkHolder` 0 it is set when the player's side is not the world's holder
// index - unless the team mark was already set and the holder occupies the player's slot. The player's bytes are
// re-read for each team, as in the original.
void mark_pass_candidates(uint32_t player, int32_t count, uint32_t checkHolder, ContextPointer context) {
    const bool compareHolder = checkHolder == 0;
    for (int32_t team = 0; team < kTeamCount; ++team) {
        const int32_t side = load<int8_t>(player + kPlayerSide);
        const int32_t slot = load<int8_t>(player + kPlayerSlot);
        const uint32_t teamRecord = load<uint32_t>(context.address + kContextTeams + 4 * team);
        const uint32_t slotRecord = load<uint32_t>(context.address + kContextSlotRecords + 4 * slot);
        uint8_t mark = 0;
        if (load<int8_t>(slotRecord) != team || side == load<int8_t>(load<uint32_t>(teamRecord + kTeamLeader) + 12) ||
            !(count > kMinimumCount)) {
            mark = 1;
        } else {
            const uint32_t world = load<uint32_t>(context.address + kContextWorld);
            if (compareHolder && load<int32_t>(world + kWorldHolder) != side) mark = 1;
            if (mark != 0 && load<uint8_t>(teamRecord + kTeamMark) != 0) {
                const int32_t holder = load<int32_t>(world + kWorldHolder);
                if (holder != kNoHolder) {
                    const uint32_t holderRecord = load<uint32_t>(context.address + kContextHolders + 4 * holder);
                    if (load<int8_t>(holderRecord + kHolderSlot) == slot) mark = 0;
                }
            }
        }
        store<uint8_t>(teamRecord + kTeamMark, mark);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A48AE, ai_mark_pass_candidates, game::player::mark_pass_candidates)
