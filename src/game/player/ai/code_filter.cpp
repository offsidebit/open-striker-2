// A filter over the action code of an AI player record: some codes are always allowed (1), some always refused (0),
// and three depend on the situation of the player and of the match.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextMatch = 4;        // word: match record
constexpr uint32_t kContextSides = 76;       // words: side records indexed by a player's side index
constexpr uint32_t kContextKinds = 56;       // word: table of kind records indexed by the AI record's kind index

constexpr uint32_t kMatchDisabled = 14680;   // s8
constexpr uint32_t kMatchEntityIndex = 14504;
constexpr uint32_t kMatchLine = 14488;       // word: record with a float at +20 and a halfword at +6
constexpr uint32_t kLineFloat = 20;
constexpr uint32_t kLineAngle = 6;

constexpr uint32_t kAiDescriptor = 0;        // word: record whose byte +17 is a type
constexpr uint32_t kAiKindIndex = 140;       // u16
constexpr uint32_t kAiCode = 199;            // byte: the action code under test
constexpr uint32_t kRecordType = 17;         // byte
constexpr uint32_t kTeamAngle = 132;         // s16
constexpr uint32_t kPlayerX = 1136;
constexpr uint32_t kPlayerZ = 1144;
constexpr uint32_t kPlayerSideIndex = 15;    // s8
constexpr uint32_t kSideEntity = 4;          // word

}  // namespace

// ai_code_allowed @0C05C99E: 1 when the AI record `ai` may use its action code in the situation of `player`, else 0.
// Codes 64, 67, 68, 69, 63, 71, 72, 73, 109, 111, 116, 123, 127 are refused. Code 110 is refused unless the match
// allows it and the line's float is at least 3.47 and the team's angle differs from the line's by under 28671;
// code 124 is refused when the player is near the middle of the pitch (|x| < 27.5, |z| < 25.1), the match flag is
// set and the player's side entity is not the match's. With a type-1 descriptor of kind type 17 only codes 124
// and 66 pass. Every other code passes.
int32_t code_allowed(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr uint8_t kTypeDescriptor = 1, kTypeKind = 17;
    constexpr float kLineLimit = 0x1.bc71c4p+1f;   // 3.4722 (0x405E38E2)
    constexpr float kHalfWidth = 0x1.b80000p+4f;   // 27.5
    constexpr float kHalfLength = 0x1.919998p+4f;  // 25.1 (0x41C8CCCC)
    constexpr int32_t kAngleLimit = 28671;
    constexpr uint8_t kCodeWide = 124, kCodeLine = 110, kCodeEdge = 66;
    constexpr uint8_t kRefused[] = {111, 109, 64, 68, 69, 116, 127, 123, 63, 71, 72, 73, 67};

    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t kind_index = load<uint16_t>(ai + kAiKindIndex);
    const uint32_t kind = load<uint32_t>(load<uint32_t>(context.address + kContextKinds) + 4 * kind_index);
    const uint8_t code = load<uint8_t>(ai + kAiCode);
    // The match record is read only on the paths that use it, as the original does: r14 is not always a record.
    const auto match_record = [&] { return load<uint32_t>(context.address + kContextMatch); };

    if (load<uint8_t>(load<uint32_t>(ai + kAiDescriptor) + kRecordType) == kTypeDescriptor &&
        load<uint8_t>(kind + kRecordType) == kTypeKind) {
        return code == kCodeWide || code == kCodeEdge ? 1 : 0;
    }
    if (code == kCodeLine) {
        if (load<int8_t>(match_record() + kMatchDisabled) != 0) return 1;
        const uint32_t line = load<uint32_t>(match_record() + kMatchLine);   // read again, as the original does
        if (kLineLimit > load<float>(line + kLineFloat)) return 0;
        const int16_t difference = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(line + kLineAngle)) -
                                                        static_cast<uint32_t>(load<int16_t>(team + kTeamAngle)));
        const int32_t magnitude = difference >= 0 ? difference : -static_cast<int32_t>(difference);
        return static_cast<int32_t>(static_cast<uint16_t>(magnitude)) >= kAngleLimit ? 1 : 0;
    }
    if (code == kCodeWide) {
        if (!(kHalfWidth > std::fabs(load<float>(player + kPlayerX)))) return 1;
        if (!(kHalfLength > std::fabs(load<float>(player + kPlayerZ)))) return 1;
        if (load<int8_t>(match_record() + kMatchDisabled) != 1) return 1;
        const uint32_t side_index =
            static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSideIndex)));
        const uint32_t side = load<uint32_t>(context.address + kContextSides + 4 * side_index);
        return load<uint32_t>(side + kSideEntity) != load<uint32_t>(match_record() + kMatchEntityIndex) ? 1 : 0;
    }
    for (const uint8_t refused : kRefused) {
        if (code == refused) return 0;
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05C99E, ai_code_allowed, game::player::code_allowed)
