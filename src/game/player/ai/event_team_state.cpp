// The per-team state block that the event setups reset: a 16-byte record at +208 chosen between two defaults and a
// one-byte flag at +221.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextSides = 24;         // context word: the sides record
constexpr uint32_t kContextTeamRecords = 76;   // context: one team record pointer per side
constexpr uint32_t kSidesFirstTeam = 8;        // sides record, signed byte: the first side's team index
constexpr uint32_t kSidesAimZ = 32;            // sides record, float: its sign picks which flag byte is read
constexpr uint32_t kEntryPlayerIndex = 12;     // entry, signed byte
constexpr uint32_t kEntryTeamIndex = 14;       // entry, signed byte
constexpr uint32_t kTeamPlayerIndex = 792;     // team record word compared with the entry's player index
constexpr uint32_t kTeamFlagPositive = 58;     // team record signed bytes: the flag source ...
constexpr uint32_t kTeamFlagOther = 59;        // ... when the sides float is not positive

constexpr uint32_t kBlockRecord = 208;         // team block: 16-byte record
constexpr uint32_t kBlockFlag = 221;           // team block: byte, 0 or 1
constexpr uint32_t kRecordBytes = 16;
constexpr uint32_t kDefaultRecord = 0x0C12BE80;    // copied when the entry is not the team's selected player
constexpr uint32_t kSelectedRecord = 0x0C12BEE0;   // copied when it is
constexpr uint32_t kFrameBytes = 4;                // the saved return address

}  // namespace

// ai_team_state_block_init @0C0695D4(block, entry): `block` is a team block, `entry` a player of a team. When the entry belongs to
// the first side's team and its player index is the one recorded in that team's record (+792), the block receives
// the second default record and its flag becomes 1 when the team record's byte at +58 (+59 when the sides float
// at +32 is not above zero) is non-zero. Otherwise it receives the first default record and the flag stays as it is.
void team_state_block_init(uint32_t block, uint32_t entry, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t sides = load<uint32_t>(context.address + kContextSides);
    const int32_t teamIndex = load<int8_t>(entry + kEntryTeamIndex);
    // The original loads the team record before it knows the entry matches.
    const uint32_t team = load<uint32_t>(context.address + kContextTeamRecords + 4 * teamIndex);
    // The byte is compared zero-extended against the sign-extended index: a negative index never matches.
    const bool sameTeam = static_cast<int32_t>(load<uint8_t>(sides + kSidesFirstTeam)) == teamIndex;
    if (sameTeam && load<int32_t>(team + kTeamPlayerIndex) == load<int8_t>(entry + kEntryPlayerIndex)) {
        const float aimZ = load<float>(sides + kSidesAimZ);
        copy_struct_words(block + kBlockRecord, kSelectedRecord, kRecordBytes);
        const int8_t source =
            aimZ > 0.0f ? load<int8_t>(team + kTeamFlagPositive) : load<int8_t>(team + kTeamFlagOther);
        store<uint8_t>(block + kBlockFlag, source == 0 ? 0 : 1);
        return;
    }
    copy_struct_words(block + kBlockRecord, kDefaultRecord, kRecordBytes);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0695D4, ai_team_state_block_init, game::player::team_state_block_init)
